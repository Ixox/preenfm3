/*
 * TR-808 drum models for the preenFM3 drum engine (909/808).
 *
 * ORIGIN
 * The bass drum, the snare drum and the hi-hats are ported from Plaits, by
 * Emilie Gillet (Mutable Instruments):
 *   https://github.com/pichenettes/eurorack, plaits/dsp/drums/
 *   analog_bass_drum.h, analog_snare_drum.h, hi_hat.h
 * They were rewritten from C++ to C and adapted to the preenFM3 drum engine
 * (909/808): its sample rate, its parameters and its levels.
 *
 * These drums were written for the preenFM3, with no code from another project:
 * cowbell, toms, congas, rimshot, claves, clap, maracas and cymbal. Only the six
 * oscillators of the cymbal are those of the hi-hats.
 *
 * HOW THE DRUMS WRITTEN FOR THE PREENFM3 WORK
 * Each one is a simple model of the sound, not of the electronic circuit.
 * The main frequencies are the commonly known ones of the TR-808. The lengths,
 * the mix and the levels were set by measurement and by ear, not from a manual.
 *   Toms       a sine that fades, its pitch falls after the hit, a little noise
 *   Congas     the same, higher and without the noise
 *   Rimshot    two very short sines, distorted
 *   Claves     one short, high sine
 *   Clap       four quick bursts of filtered noise, then a tail
 *   Maracas    one short burst of high noise
 *   Cowbell    two square waves, filtered, a hit and then a tail
 *   Cymbal     the six square waves of the hi-hats, in a low and a high band
 *              that fade at different speeds
 *
 * The filters, the noise and the distortions are those of the 909 (9W9 / X0X,
 * GPL-3.0), see 9W9/drum909_dsp.h.
 *
 * LICENSE
 * Parts ported from Plaits:  Copyright 2016 Emilie Gillet, MIT license (below)
 * Port and other drums:      Copyright 2026 Xavier Hosxe, GPL-3.0-or-later
 *
 * ---- MIT license of Plaits ----
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */
#include "drum808.h"

#define D8_SILENCE 1.0e-4f

/* ===================================================================== */
/* Parameters                                                             */
/* ===================================================================== */
static const char *const d8_dist_names[7] = { "Diode", "Clip", "SAT", "BFZ", "PDIST", "Fold", "Crush" };

#define POT(nm, d) { nm, 127, d, 0 }
#define NONE       { 0, 0, 0, 0 }
#define DIST       { "Dist", 6, 0, d8_dist_names }

static const x0x_param_t d8_params[D8_NUM][D8_NUM_PARAMS] = {
    /* Tune             Decay             Tone             Snappy             Drive              Dist */
    { POT("Tune", 64),  POT("Decay", 64), POT("Tone", 40), NONE,              POT("Drive", 0),   DIST },   /* BD */
    { POT("Tune", 64),  NONE,             POT("Tone", 64), POT("Snappy", 64), POT("Drive", 0),   DIST },   /* SD */
    { POT("Tune", 64),  POT("Decay", 48), POT("Tone", 64), NONE,              POT("Drive", 0),   DIST },   /* CH */
    { POT("Tune", 64),  POT("Decay", 76), POT("Tone", 64), NONE,              POT("Drive", 0),   DIST },   /* OH */
    { POT("Tune", 64),  POT("Decay", 64), NONE,            NONE,              POT("Drive", 0),   DIST },   /* CB */
    { POT("Tune", 64),  POT("Decay", 64), POT("Noise", 40), NONE,             POT("Drive", 0),   DIST },   /* LT */
    { POT("Tune", 64),  POT("Decay", 64), POT("Noise", 40), NONE,             POT("Drive", 0),   DIST },   /* MT */
    { POT("Tune", 64),  POT("Decay", 64), POT("Noise", 40), NONE,             POT("Drive", 0),   DIST },   /* HT */
    { POT("Tune", 64),  POT("Decay", 64), NONE,            NONE,              POT("Drive", 0),   DIST },   /* RS */
    { POT("Tune", 64),  POT("Decay", 64), NONE,            NONE,              POT("Drive", 0),   DIST },   /* CP */
    { POT("Tune", 64),  POT("Decay", 64), POT("Tone", 64), NONE,              POT("Drive", 0),   DIST },   /* CY */
};

/* Name, range and default of a parameter, 0 if the drum does not have it. */
const x0x_param_t *drum808_param(int drum, int i)
{
    if (drum < 0 || drum >= D8_NUM || i < 0 || i >= D8_NUM_PARAMS || d8_params[drum][i].name == 0)
        return 0;
    return &d8_params[drum][i];
}

/* Knob (0 to 127) to a value from lo to hi, on an exponential curve. */
static float d8_exp(int pot, float lo, float hi)
{
    return lo * fm_exp2f(fm_log2f(hi / lo) * (float)pot * (1.0f / 127.0f));
}

/* Time in ms to the factor applied to each sample to fade out (-60 dB). */
static float d8_decay(float ms) { return fm_expf(-6.9078f / (ms * D9_MS)); }

/* the bank of oscillators of the machine (hats, cowbell, cymbal), in Hz */
static const float d8_metal[6] = { 205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f };

/* Sets one parameter of a hi-hat. */
static void d8_set_hat(d8_hat_t *v, int oh, int i, int value)
{
    if (i == D8_TUNE) {
        const float t = d8_exp(value, 0.5f, 2.0f);
        for (int o = 0; o < 6; ++o)
            v->inc[o] = d9_inc(d8_metal[o] * t);
    } else if (i == D8_DECAY) {
        v->r_hit = d8_decay(oh ? d8_exp(value, 100.0f, 2000.0f) : d8_exp(value, 25.0f, 500.0f));
    } else if (i == D8_TONE) {
        const float fc = d8_exp(value, 4000.0f, 12500.0f);
        d9_biquad_set(&v->bp, D9_BP, fc, 3.0f);
        d9_biquad_set(&v->hp, D9_HP, fc * 0.95f, 0.7071f);
    }
}

/* Sets the pitch and the length of a fading sine. */
static void d8_ring_set(d8_ring_t *v, float hz, float ms)
{
    v->w = 2.0f * fm_sinf(FM_PI * hz / D9_SR);
    v->r = d8_decay(ms);
}

/* Pitch and length of a tom, or of its conga. */
static void d8_prep_tom(d8_tom_t *v, int n)
{
    static const float hz[2][3] = { { 90.0f, 135.0f, 190.0f }, { 190.0f, 280.0f, 410.0f } };
    static const float ms[2][3] = { { 420.0f, 330.0f, 260.0f }, { 330.0f, 240.0f, 190.0f } };
    d8_ring_set(&v->ring, hz[v->alt][n] * v->tune, ms[v->alt][n] * v->decay);
    v->bend = v->alt ? 0.06f : 0.28f;
    v->nz_r = d8_decay(ms[0][n] * 1.6f * v->decay);
}

/* Pitch and length of the rimshot, or of the claves. */
static void d8_prep_rim(d8_rim_t *v)
{
    if (v->alt) {
        d8_ring_set(&v->ring[0], 2500.0f * v->tune, 60.0f * v->decay);
    } else {
        d8_ring_set(&v->ring[0], 1667.0f * v->tune, 25.0f * v->decay);
        d8_ring_set(&v->ring[1], 455.0f * v->tune, 30.0f * v->decay);
    }
}

/* Filter and length of the clap, or of the maracas. */
static void d8_prep_clap(d8_clap_t *v)
{
    if (v->alt) {
        d9_biquad_set(&v->filter, D9_HP, 5500.0f * v->tune, 0.9f);
        v->tail_r = d8_decay(75.0f * v->decay);
    } else {
        d9_biquad_set(&v->filter, D9_BP, 1050.0f * v->tune, 1.6f);
        v->tail_r = d8_decay(420.0f * v->decay);
    }
}

/* Sets one parameter of a drum: converts the knob to what the sound needs. */
void drum808_set(drum808_t *k, int drum, int i, int value)
{
    const x0x_param_t *p = drum808_param(drum, i);
    if (p == 0)
        return;
    if (value < 0) value = 0;
    if (value > p->max) value = p->max;
    const float t = (float)value * (1.0f / 127.0f);

    if (i == D8_DRIVE || i == D8_DIST) {
        d8_out_t *o = &k->out[drum];
        if (i == D8_DRIVE)
            o->drive = value;
        d9_shape_prep(&o->shape, x0x_pot_exp[X0X_EXP_DRIVE][o->drive], i == D8_DIST ? value : o->shape.type);
        return;
    }

    switch (drum) {
    case D8_BD: {
        d8_bd_t *v = &k->bd;
        if (i == D8_TUNE) v->f0 = d8_exp(value, 35.0f, 75.0f) / D9_SR;
        else if (i == D8_DECAY) v->q = d8_exp(value, 2600.0f, 80000.0f);
        else if (i == D8_TONE) { v->tone = d8_exp(value, 4.0f, 512.0f); v->leak = 0.08f * (t + 0.25f); }
        break;
    }
    case D8_SD: {
        d8_sd_t *v = &k->sd;
        if (i == D8_TUNE) {
            const float f0 = d8_exp(value, 120.0f, 270.0f) / D9_SR;
            for (int m = 0; m < 2; ++m) {
                const float f = f0 * (float)(m + 1);
                v->g[m] = fm_tanf(FM_PI * f);
                v->r[m] = 1.0f / (1.0f + f * (m == 0 ? 11000.0f : 2750.0f));
                v->h[m] = 1.0f / (1.0f + v->r[m] * v->g[m] + v->g[m] * v->g[m]);
            }
            d9_biquad_set(&v->noise_bp, D9_BP, f0 * 16.0f * D9_SR, 1.1f);
        } else if (i == D8_TONE) {
            v->mix[0] = 1.5f + (1.0f - t) * (1.0f - t) * 4.5f;
            v->mix[1] = 2.0f * t + 0.15f;
        } else if (i == D8_SNAPPY) {
            v->snappy = t;
            v->leak = t * (2.0f - t) * 0.1f;
        }
        break;
    }
    case D8_CH:
    case D8_OH:
        d8_set_hat(&k->hat[drum - D8_CH], drum == D8_OH, i, value);
        break;
    case D8_LT:
    case D8_MT:
    case D8_HT: {
        d8_tom_t *v = &k->tom[drum - D8_LT];
        if (i == D8_TUNE) v->tune = d8_exp(value, 0.6f, 1.6667f);
        else if (i == D8_DECAY) v->decay = d8_exp(value, 0.25f, 4.0f);
        else v->noise = t * t;
        d8_prep_tom(v, drum - D8_LT);
        break;
    }
    case D8_RS:
        if (i == D8_TUNE) k->rim.tune = d8_exp(value, 0.5f, 2.0f);
        else k->rim.decay = d8_exp(value, 0.33f, 3.0f);
        d8_prep_rim(&k->rim);
        break;
    case D8_CP:
        if (i == D8_TUNE) k->clap.tune = d8_exp(value, 0.5f, 2.0f);
        else k->clap.decay = d8_exp(value, 0.25f, 4.0f);
        d8_prep_clap(&k->clap);
        break;
    case D8_CY: {
        d8_cym_t *v = &k->cym;
        if (i == D8_TUNE) {
            const float f = d8_exp(value, 0.5f, 2.0f);
            for (int o = 0; o < 6; ++o)
                v->inc[o] = d9_inc(d8_metal[o] * f);
        } else if (i == D8_DECAY) {
            v->r = d8_decay(d8_exp(value, 400.0f, 5000.0f));
        } else {
            v->mix_lo = 1.2f * (1.0f - t);
            v->mix_hi = 5.0f * t;
        }
        break;
    }
    default: {
        d8_cb_t *v = &k->cb;
        if (i == D8_TUNE) {
            const float f = d8_exp(value, 0.5f, 2.0f);
            v->inc[0] = d9_inc(d8_metal[4] * f);
            v->inc[1] = d9_inc(d8_metal[5] * f);
            d9_biquad_set(&v->bp, D9_BP, 1150.0f * f, 1.2f);
        } else if (i == D8_DECAY) {
            v->r = d8_decay(d8_exp(value, 100.0f, 2500.0f));
        }
        break;
    }
    }
}

/* Clears everything and sets the default sounds. */
void drum808_init(drum808_t *k)
{
    uint8_t *p = (uint8_t *)k;
    for (unsigned i = 0; i < sizeof(*k); ++i)
        p[i] = 0;
    k->sd.noise_r = d8_decay(330.0f);
    k->cb.hit_r = d8_decay(55.0f);
    d9_biquad_set(&k->rim.hp, D9_HP, 400.0f, 0.7071f);
    d9_biquad_set(&k->cym.lo, D9_BP, 3440.0f, 1.8f);
    d9_biquad_set(&k->cym.hi, D9_BP, 7100.0f, 1.2f);
    for (int o = 0; o < 6; ++o)     /* spread, or the first hit clicks */
        k->cym.ph[o] = (uint32_t)o * 0x2AAAAAAAu;
    for (int n = 0; n < 3; ++n)     /* before the pots: none can be 0 */
        k->tom[n].tune = k->tom[n].decay = 1.0f;
    k->rim.tune = k->rim.decay = k->clap.tune = k->clap.decay = 1.0f;
    for (int d = 0; d < D8_NUM; ++d)
        for (int i = 0; i < D8_NUM_PARAMS; ++i)
            drum808_set(k, d, i, d8_params[d][i].def);
}

/* ===================================================================== */
/* Triggers                                                               */
/* ===================================================================== */
/* Starts a drum. */
void drum808_trigger(drum808_t *k, int drum, int alt, float vel, float gain)
{
    if (drum < 0 || drum >= D8_NUM)
        return;
    /* the level that makes each drum as loud as its 909 neighbour */
    static const float level[2][D8_NUM] = {
        { 1.9f, 2.3f, 1.1f, 1.0f, 1.1f, 1.3f, 1.3f, 1.4f, 0.7f, 1.7f, 1.0f },
        { 1.9f, 2.3f, 1.1f, 1.0f, 1.1f, 1.3f, 1.3f, 1.3f, 0.6f, 1.1f, 1.0f },    /* the other sounds */
    };
    const float height = 3.0f + 7.0f * vel;
    d8_out_t *o = &k->out[drum];
    alt = alt != 0;
    o->gain = gain * level[alt][drum];
    o->pre = 1.0f;
    o->active = 1;

    switch (drum) {
    case D8_BD:
        k->bd.pulse_left = (int32_t)(1.0f * D9_MS);
        k->bd.fm_left = (int32_t)(6.0f * D9_MS);
        k->bd.height = height;
        k->bd.lp_out = 0.0f;
        o->pre = 10.0f / height;        /* the strike sets the colour, the kit sets the level */
        break;
    case D8_SD:
        k->sd.pulse_left = (int32_t)(1.0f * D9_MS);
        k->sd.height = height;
        k->sd.noise_env = 0.2f * height;
        o->pre = 10.0f / height;
        break;
    case D8_CH:
    case D8_OH: {
        d8_hat_t *v = &k->hat[drum - D8_CH];
        v->env = 1.0f;
        v->r = v->r_hit;
        break;
    }
    case D8_LT:
    case D8_MT:
    case D8_HT: {
        d8_tom_t *v = &k->tom[drum - D8_LT];
        v->alt = alt;
        d8_prep_tom(v, drum - D8_LT);
        v->ring.b = 1.0f;
        v->bend_env = 1.0f;
        v->click = 0.15f + 0.25f * vel;
        v->nz_env = alt ? 0.0f : v->noise;
        break;
    }
    case D8_RS:
        k->rim.alt = alt;
        d8_prep_rim(&k->rim);
        k->rim.ring[0].b = 1.0f;
        k->rim.ring[1].a = k->rim.ring[1].b = 0.0f;
        if (!alt)
            k->rim.ring[1].b = 0.8f;
        break;
    case D8_CP: {
        d8_clap_t *v = &k->clap;
        v->alt = alt;
        d8_prep_clap(v);
        v->env = alt ? 0.0f : 1.0f;
        v->r = d8_decay(17.0f);
        v->tail = alt ? 1.0f : 0.0f;
        v->bursts = alt ? 0 : 3;
        v->left = (int32_t)(10.0f * D9_MS);
        break;
    }
    case D8_CY:
        k->cym.env = 1.0f;
        k->cym.strike = 1.0f;
        break;
    default:
        k->cb.env = 0.45f;
        k->cb.hit = 0.55f;
        break;
    }
}

/* Fades out a hi-hat quickly, when the other one is played. */
void drum808_choke(drum808_t *k, int drum)
{
    if (drum == D8_CH || drum == D8_OH)
        k->hat[drum - D8_CH].r = d8_decay(3.0f);
}

/* Is this drum still sounding? */
int drum808_active(const drum808_t *k, int drum)
{
    return drum >= 0 && drum < D8_NUM && k->out[drum].active;
}

/* ===================================================================== */
/* Rendering                                                              */
/* ===================================================================== */
/* Softens the negative half of the wave, like a diode. */
static inline float d8_diode(float x)
{
    if (x >= 0.0f)
        return x;
    x *= 2.0f;
    return 0.7f * x / (1.0f - x);
}

/* Bass drum: a resonator hit by a short pulse, its pitch falls after the hit. */
static float d8_render_bd(d8_bd_t *v, float *out, int n)
{
    const float pulse_r = 1.0f - 1.0f / (0.2f * D9_MS);
    const float lp_c = 1.0f / (0.1f * D9_MS);
    const float retrig_r = 1.0f - 1.0f / (50.0f * D9_MS);
    const float scale = 0.001f / v->f0;
    const float tone_f = fm_minf(v->f0 * v->tone, 1.0f);
    float peak = v->pulse_left > 0 || v->fm_left > 0 ? 1.0f : 0.0f;
    for (int i = 0; i < n; ++i) {
        if (v->pulse_left > 0)
            v->pulse = --v->pulse_left ? v->height : v->height - 1.0f;
        else
            v->pulse *= pulse_r;
        v->pulse_lp += lp_c * (v->pulse - v->pulse_lp);
        const float pulse = d8_diode((v->pulse - v->pulse_lp) + v->pulse * 0.044f);

        float fm = 0.0f;
        if (v->fm_left > 0) {
            fm = 1.0f;
            v->retrig = --v->fm_left ? 0.0f : -0.8f;
        } else {
            v->retrig *= retrig_r;
        }
        v->fm_lp += lp_c * (fm - v->fm_lp);

        const float punch = 0.7f + d8_diode(10.0f * v->lp_out - 1.0f);
        const float f = fm_clampf(v->f0 * (1.0f + v->fm_lp * 1.7f + punch * 0.04f), 0.0f, 0.4f);

        const float g = f * (3.14159265f + 11.584f * f * f);     /* tan(pi f), f is small */
        const float r = 1.0f / (1.0f + v->q * f);
        const float hp = ((pulse - v->retrig * 0.2f) * scale - (r + g) * v->res.s1 - v->res.s2)
                       / (1.0f + r * g + g * g);
        const float bp = g * hp + v->res.s1;
        v->res.s1 = g * hp + bp;
        v->lp_out = g * bp + v->res.s2;
        v->res.s2 = g * bp + v->lp_out;

        v->tone_lp += tone_f * (pulse * v->leak + bp - v->tone_lp);
        out[i] = v->tone_lp;
        peak = fm_maxf(peak, fm_fabsf(v->tone_lp));
    }
    return peak;
}

/* Snare: two resonators for the drum, filtered noise for the snares. */
static float d8_render_sd(d8_sd_t *v, const float *nz, float *out, int n)
{
    const float pulse_r = 1.0f - 1.0f / (0.1f * D9_MS);
    const float snappy = fm_clampf(v->snappy * 1.1f - 0.05f, 0.0f, 1.0f);
    float peak = v->pulse_left > 0 ? 1.0f : 0.0f;
    for (int i = 0; i < n; ++i) {
        if (v->pulse_left > 0)
            v->pulse = --v->pulse_left ? v->height : v->height - 1.0f;
        else
            v->pulse *= pulse_r;
        v->pulse_lp += 0.75f * (v->pulse - v->pulse_lp);

        float shell = 0.0f;
        for (int m = 0; m < 2; ++m) {
            const float x = m == 0 ? (v->pulse - v->pulse_lp) + 0.006f * v->pulse : 0.026f * v->pulse;
            const float hp = (x - (v->r[m] + v->g[m]) * v->res[m].s1 - v->res[m].s2) * v->h[m];
            const float bp = v->g[m] * hp + v->res[m].s1;
            v->res[m].s1 = v->g[m] * hp + bp;
            const float lp = v->g[m] * bp + v->res[m].s2;
            v->res[m].s2 = v->g[m] * bp + lp;
            shell += v->mix[m] * (bp + x * v->leak);
        }
        shell = d9_tanh(shell);

        v->noise_env *= v->noise_r;
        const float x = nz[i] > 0.0f ? nz[i] * v->noise_env * snappy * 2.0f : 0.0f;
        const float y = d9_biquad_tick(&v->noise_bp, x) * 0.8f + shell * (1.0f - snappy);
        out[i] = y;
        peak = fm_maxf(peak, fm_fabsf(y));
    }
    return peak;
}

/* Next sample of a fading sine. */
static inline float d8_ring_tick(d8_ring_t *v, float w)
{
    v->a = (v->a + w * v->b) * v->r;
    v->b = (v->b - w * v->a) * v->r;
    return v->a;
}

/* Tom: a fading sine whose pitch falls, a click and soft noise. Conga: no noise. */
static float d8_render_tom(d8_tom_t *v, const float *nz, float *out, int n)
{
    const float bend_r = 1.0f - 1.0f / (30.0f * D9_MS);
    const float click_r = 1.0f - 1.0f / (0.6f * D9_MS);
    for (int i = 0; i < n; ++i) {
        const float y = d8_ring_tick(&v->ring, v->ring.w * (1.0f + v->bend * v->bend_env));
        v->bend_env *= bend_r;
        v->click_lp += 0.4f * (v->click - v->click_lp);
        v->click *= click_r;
        v->nz_lp += 0.11f * (nz[i] * v->nz_env - v->nz_lp);
        v->nz_env *= v->nz_r;
        out[i] = y + v->click_lp + v->nz_lp;
    }
    return fm_fabsf(v->ring.a) + fm_fabsf(v->ring.b) + v->nz_env + v->click;
}

/* Rimshot: two short sines, distorted. Claves: one short sine. */
static float d8_render_rim(d8_rim_t *v, float *out, int n)
{
    for (int i = 0; i < n; ++i) {
        float y = d8_ring_tick(&v->ring[0], v->ring[0].w);
        if (!v->alt) {
            y += d8_ring_tick(&v->ring[1], v->ring[1].w);
            y = d9_tanh(3.0f * y + 0.6f) - 0.537f;
        }
        out[i] = d9_biquad_tick(&v->hp, y);
    }
    float peak = v->alt ? 0.0f : fm_fabsf(v->ring[1].a) + fm_fabsf(v->ring[1].b);
    return peak + fm_fabsf(v->ring[0].a) + fm_fabsf(v->ring[0].b);
}

/* Clap: four bursts of noise and a tail. Maracas: one burst. */
static float d8_render_clap(d8_clap_t *v, const float *nz, float *out, int n)
{
    const float rise = 1.0f / (4.0f * D9_MS);
    for (int i = 0; i < n; ++i) {
        float e;
        if (v->alt) {
            v->env += rise * (1.0f - v->env);
            e = v->env * v->tail;
        } else {
            if (v->bursts > 0 && --v->left <= 0) {
                v->left = (int32_t)(10.0f * D9_MS);
                v->env = 1.0f;
                if (--v->bursts == 0) {
                    v->r = d8_decay(60.0f);
                    v->tail = 0.35f;
                }
            }
            v->env *= v->r;
            e = v->env + v->tail;
        }
        v->tail *= v->tail_r;
        out[i] = d9_biquad_tick(&v->filter, nz[i] * e);
    }
    return v->bursts > 0 ? 1.0f : v->tail + (v->alt ? 0.0f : v->env);
}

/* Cymbal: six square waves in two bands, the high one fades first. */
static float d8_render_cym(d8_cym_t *v, float *out, int n)
{
    const float strike_r = 1.0f - 1.0f / (25.0f * D9_MS);
    for (int i = 0; i < n; ++i) {
        uint32_t high = 0;
        for (int o = 0; o < 6; ++o) {
            v->ph[o] += v->inc[o];
            high += v->ph[o] >> 31;
        }
        const float x = (float)high * 0.33f - 1.0f;
        const float e = v->env;
        const float lo = d9_biquad_tick(&v->lo, x) * v->mix_lo * e;
        const float hi = d9_biquad_tick(&v->hi, x) * (v->mix_hi * e * e + v->strike);
        out[i] = lo + hi;
        v->env *= v->r;
        v->strike *= strike_r;
    }
    return v->env;
}

/* Hi-hat: six square waves, filtered and distorted, that fade out. */
static float d8_render_hat(d8_hat_t *v, float *out, int n)
{
    for (int i = 0; i < n; ++i) {
        uint32_t high = 0;
        for (int o = 0; o < 6; ++o) {
            v->ph[o] += v->inc[o];
            high += v->ph[o] >> 31;
        }
        float s = d9_biquad_tick(&v->bp, (float)high * 0.33f - 1.0f) * 3.0f;
        s *= s > 0.0f ? 4.0f : 0.1f;
        s = s / (1.0f + fm_fabsf(s));
        out[i] = d9_biquad_tick(&v->hp, (s + 0.1f) * v->env);
        v->env *= v->r;
    }
    return v->env;
}

/* Next sample of a square wave, with smooth edges to avoid harsh noise. */
static inline float d8_square(uint32_t ph, uint32_t inc)
{
    const float dt = (float)inc;
    float y = ph >> 31 ? -1.0f : 1.0f;
    uint32_t to_edge = ph << 1 >> 1;                    /* since the last edge */
    if (to_edge < inc) {
        const float t = (float)to_edge / dt - 1.0f;
        y += y * -(t * t);
    } else if ((to_edge = 0x80000000u - to_edge) < inc) {
        const float t = 1.0f - (float)to_edge / dt;
        y += y * -(t * t);
    }
    return y;
}

/* Cowbell: two square waves, filtered, with a hit and a tail. */
static float d8_render_cb(d8_cb_t *v, float *out, int n)
{
    for (int i = 0; i < n; ++i) {
        v->ph[0] += v->inc[0];
        v->ph[1] += v->inc[1];
        const float s = d8_square(v->ph[0], v->inc[0]) + d8_square(v->ph[1], v->inc[1]);
        out[i] = d9_biquad_tick(&v->bp, s * (v->hit + v->env)) * 0.6f;
        v->hit *= v->hit_r;
        v->env *= v->r;
    }
    return v->env;
}

/* Renders one block of a drum, then applies its drive and level. */
void drum808_render(drum808_t *k, int drum, const float *nz, float *out, int n)
{
    float peak;
    switch (drum) {
    case D8_BD: peak = d8_render_bd(&k->bd, out, n); break;
    case D8_SD: peak = d8_render_sd(&k->sd, nz, out, n); break;
    case D8_CH:
    case D8_OH: peak = d8_render_hat(&k->hat[drum - D8_CH], out, n); break;
    case D8_LT:
    case D8_MT:
    case D8_HT: peak = d8_render_tom(&k->tom[drum - D8_LT], nz, out, n); break;
    case D8_RS: peak = d8_render_rim(&k->rim, out, n); break;
    case D8_CP: peak = d8_render_clap(&k->clap, nz, out, n); break;
    case D8_CY: peak = d8_render_cym(&k->cym, out, n); break;
    default: peak = d8_render_cb(&k->cb, out, n); break;
    }
    d8_out_t *o = &k->out[drum];
    if (o->drive > 0) {
        for (int i = 0; i < n; ++i)
            out[i] = d9_shape(&o->shape, fm_clampf(out[i] * o->pre, -1.0f, 1.0f), o->crush_st) * o->gain;
    } else {
        const float g = o->pre * o->gain;
        for (int i = 0; i < n; ++i)
            out[i] *= g;
    }
    if (peak < D8_SILENCE)
        o->active = 0;
}
