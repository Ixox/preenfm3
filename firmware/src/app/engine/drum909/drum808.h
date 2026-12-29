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
#pragma once
#include <stdint.h>
#include "drum909_dsp.h"
#include "x0x_param.h"

#define D8_BLOCK 32         /* most samples per drum808_render() */

/* The same number means the same parameter on every drum. */
enum { D8_TUNE, D8_DECAY, D8_TONE, D8_SNAPPY, D8_DRIVE, D8_DIST, D8_NUM_PARAMS };
enum { D8_BD, D8_SD, D8_CH, D8_OH, D8_CB, D8_LT, D8_MT, D8_HT, D8_RS, D8_CP, D8_CY, D8_NUM };

/* what every drum has */
typedef struct {
    d9_shape_t shape;
    float crush_st[2];
    float pre, gain;        /* before and after the drive */
    int32_t drive;          /* 0: clean */
    int32_t active;
} d8_out_t;

/* trapezoidal state variable filter, used as a decaying resonator */
typedef struct {
    float s1, s2;
} d8_svf_t;

typedef struct {
    float f0, q, tone, leak;
    float pulse, height, pulse_lp, fm_lp, retrig, lp_out, tone_lp;
    d8_svf_t res;
    int32_t pulse_left, fm_left;
} d8_bd_t;

typedef struct {
    float g[2], r[2], h[2], mix[2];
    float snappy, leak, noise_env, noise_r;
    float pulse, height, pulse_lp;
    d8_svf_t res[2];
    d9_biquad_t noise_bp;
    int32_t pulse_left;
} d8_sd_t;

typedef struct {
    uint32_t ph[6], inc[6];
    d9_biquad_t bp, hp;
    float env, r, r_hit;
} d8_hat_t;

typedef struct {
    uint32_t ph[2], inc[2];
    d9_biquad_t bp;
    float hit, hit_r, env, r;
} d8_cb_t;

/* sine that decays: a strike is added to b, a is the output */
typedef struct {
    float a, b, w, r;
} d8_ring_t;

/* tom, or conga (alt) */
typedef struct {
    d8_ring_t ring;
    float tune, decay, noise;
    float bend, bend_env, click, click_lp;
    float nz_env, nz_r, nz_lp;
    int32_t alt;
} d8_tom_t;

/* rimshot, or claves (alt) */
typedef struct {
    d8_ring_t ring[2];
    d9_biquad_t hp;
    float tune, decay;
    int32_t alt;
} d8_rim_t;

/* clap, or maracas (alt) */
typedef struct {
    d9_biquad_t filter;
    float tune, decay;
    float env, r, tail, tail_r;
    int32_t left, bursts;       /* samples to the next burst, bursts to come */
    int32_t alt;
} d8_clap_t;

typedef struct {
    uint32_t ph[6], inc[6];
    d9_biquad_t lo, hi;
    float mix_lo, mix_hi;
    float env, r, strike;
} d8_cym_t;

typedef struct {
    d8_out_t out[D8_NUM];
    d8_bd_t bd;
    d8_sd_t sd;
    d8_hat_t hat[2];        /* CH OH */
    d8_cb_t cb;
    d8_tom_t tom[3];        /* LT MT HT */
    d8_rim_t rim;
    d8_clap_t clap;
    d8_cym_t cym;
} drum808_t;

void drum808_init(drum808_t *k);
/* vel 0..1 sets the colour of the attack, gain the level; alt plays the other
 * sound of the voice: conga, claves, maracas */
void drum808_trigger(drum808_t *k, int drum, int alt, float vel, float gain);
/* 3 ms fade of a hat */
void drum808_choke(drum808_t *k, int drum);
/* writes n samples (n <= D8_BLOCK); nz is white noise, n samples */
void drum808_render(drum808_t *k, int drum, const float *nz, float *out, int n);
int drum808_active(const drum808_t *k, int drum);

/* 0 when the drum has no such parameter */
const x0x_param_t *drum808_param(int drum, int i);
void drum808_set(drum808_t *k, int drum, int i, int value);
