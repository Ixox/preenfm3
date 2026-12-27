// =============================================================================
// OscSection.h — the complete oscillator section of one JT-8000 v2 voice
// =============================================================================
//
// ROLE (Pass 4, Step 3)
//   Everything before the filter: two oscillator units (each owning an
//   OscCore for the 13 basic waves AND a SupersawOsc), the sub oscillator,
//   the noise source, ring modulation, cross-modulation, hard sync, and the
//   section mixer.  Replaces Phase 1's single OscSaw inside Voice.
//
// V1 FIDELITY NOTES (each verified against the uploaded source)
//   * Sync: OSC2 is the MASTER, OSC1 the slave (AudioSynthOscSync wiring).
//     Supersaw cannot participate in sync — the combination did not exist
//     in v1 (the sync engine had its own plain cores); selecting supersaw
//     on a synced oscillator simply renders it unsynced.
//   * Cross-mod, two selectable laws (mix.xmod_type, see setXmodType):
//     JtXmod — OSC2 output exponentially FMs OSC1 at depth × 10 octaves
//     full scale (v1 routed the same signal into the ±10-octave FM mixer);
//     JpXmod — the JP-8000 law, measured on a JE-8086 (2026-10-24 capture,
//     xmod/xmod-sync-capture-analysis): through-zero linear FM by a FIXED
//     frequency deviation, OSC1 Hz = f1 + 69.0 Hz × knob(0..127) × OSC2,
//     independent of OSC1's and OSC2's pitch; free-running (no phase lock —
//     non-octave intervals are inharmonic on the JP).  With sync on, the JP
//     clocks the slave from OSC1's UNMODULATED pitch and scales X-MOD by
//     0.623 (see render()).
//     JtXmod only (JT_XMOD_RESET, below): OSC1's phase restarts on every OSC2 wrap,
//     which v1 did not do.  Measured against a JE-8086 (JP-8000 DSP
//     emulation), 2026-09-30: the reference stays ~99 % harmonic of OSC2's
//     period through a full PWM sweep; free-running exp-FM measured ~1 %
//     (inharmonic "clang").  Only the reset model reproduced the reference
//     (formant on h15, fitted depth ≈ 3.9 oct at the knob used).
//   * Ring: v1's two AudioEffectMultiply units both computed osc1 × osc2
//     (verified: identical input cables).  v2 computes the product ONCE and
//     applies gain (ring1 + ring2) — mathematically identical output.
//   * Sub: SINE one octave below the note, level × 0.9 headroom.  (The v1
//     header comment says "square"; the v1 CODE says begin(WAVEFORM_SINE) —
//     the code is what every patch heard, so sine it is.)
//   * Units: detune ±12 st, fine ±100 cents, freq DC ±24 st (v1's CC was
//     unipolar 0..+24; the v2 table made the range bipolar — a superset
//     with an identical default), shape DC -1..1 -> pulse width 0..1.
//
// ONE DELIBERATE FIX (flagged, needs no patch migration)
//   v1's MIX_BALANCE wrote the SAME mixer gains as OSC1_MIX/OSC2_MIX —
//   whichever CC arrived last silently overwrote the other.  v2 composes:
//     gain1 = mixOsc1 × min(1, 1 − balance)
//     gain2 = mixOsc2 × min(1, 1 + balance)
//   Balance keeps its v1 linear crossfade law, mix levels keep theirs, and
//   at the default (balance = 0) the two are exactly v1-equivalent.
//
// CPU DISCIPLINE ("do not calculate if not required")
//   Per block, each source renders ONLY if audible or needed as a modulator:
//   osc2 runs when its mix, ring, cross-mod or sync demands it; sub, noise
//   and the ring product are skipped at zero level; pitch recomputes its
//   exp2f only when a pitch-affecting parameter actually changed.
//
// © 2026 Kris Bishop — MIT licensed.
// =============================================================================
#pragma once

#include <stdint.h>
#include <stddef.h>

#include "core/AudioConfig.h"
#include "core/dsp/OscCore.h"
#include "core/dsp/SupersawOsc.h"
#include "core/dsp/JpFeedbackOsc.h"
#include "core/dsp/FeedbackComb.h"

// -----------------------------------------------------------------------------
// X-MOD phase lock (compile-time option, DEFAULT ON) — JtXmod ONLY.
//   1 = the JT-8000 lock: while X-MOD depth > 0 (and SYNC is off), OSC1
//       resets its phase at each OSC2 wrap, so the cross-modulated tone is
//       periodic at OSC2's pitch — harmonic, "sync-like", formant moves
//       with OSC2 pulse width.  Costs one extra wrap-buffer write in OSC2's
//       render and one compare per sample in OSC1's — only while X-MOD is on.
//       NOTE (2026-10-24 JE-8086 capture): the JP itself does NOT lock — its
//       X-MOD is inharmonic at non-octave intervals; the earlier "harmonic"
//       readings were all octave intervals.  JpXmod therefore never locks;
//       JtXmod keeps this lock as its own (signed-off) character.
//   0 = v1 behaviour: free-running exponential FM (inharmonic).  Kept for
//       A/B only — define -DJT_XMOD_RESET=0 in platformio.ini build_flags.
//   Not applied when: SYNC is on (OSC1 is then the sync master — existing
//   delayed-feed path is unchanged), OSC2 is supersaw (no wrap point), or
//   OSC1 is supersaw (SupersawOsc has no sync input).
// -----------------------------------------------------------------------------
#ifndef JT_XMOD_RESET
#define JT_XMOD_RESET 1
#endif

namespace JT {

class OscSection {
public:
    // --- note events (control plane, called from Voice) ---
    // seedBase decorrelates the two units' and S&H/noise randomness per
    // voice while keeping the whole engine deterministic for tests/renders.
    void noteOn(float noteHz, uint32_t seedBase);

    // LEGATO retune (bass-seq Phase 2, voice.legato): move both units and the
    // sub to a new note frequency WITHOUT the noteOn resets — oscillator
    // phases, supersaw phases, noise seeds and the pitch-mod ramp all carry
    // on, so a legato note change is continuous (no click, no phase restart).
    // Only the pitch-dirty flags are raised; the actual increments are
    // recomputed lazily by the existing per-unit pitch path, exactly as a
    // detune/offset edit would.  Cost: a few stores, at note rate.
    void retune(float noteHz);

    // --- per-unit parameters (unit 0 = OSC1, unit 1 = OSC2) ---
    void setWave(int unit, int waveOption);            // osc_wave index
    void setPitchOffset(int unit, int option);         // {-24,-12,0,+12,+24}
    void setFineTuneCents(int unit, float cents);      // ±100
    void setDetuneSemis(int unit, float semis);        // ±12
    void setFreqDcSemis(int unit, float semis);        // ±24
    void setShapeDc(int unit, float dc);               // -1..1 -> width
    void setSupersawDetune(int unit, float v01);
    void setSupersawMix(int unit, float v01);
    void setFeedbackAmount(int unit, float v01);       // JP-8000 comb loop
    void setFeedbackMix(int unit, float v01);
    // JP-8000 FEEDBACK OSC (wave "JFBK") — Ctrl2 FEEDBACK AMOUNT, 0..1
    // (osc<n>.jfbk_feedback).  Ctrl1 HARMONICS rides the shared SHAPE route
    // (setShapeDc + the LFO1 shape lane).  Independent of the FeedbackComb.
    void setJfbkFeedback(int unit, float v01);
    // One kDelaySamples slice of the platform's comb pool per unit —
    // see FeedbackComb::attachStorage for the DTCM/OCRAM rationale.
    void attachCombStorage(int unit, float* line);
    void attachJfbkStorage(int unit, int16_t* line);    // JpFeedbackOsc echo
    void setRingMix(int unit, float v01);              // gains SUM (see note)
    void setArbTable(int unit, const int16_t* data, uint16_t len);

    // --- section mixer & interactions ---
    void setMixOsc1(float v01)      { _mix1 = v01; }
    void setMixOsc2(float v01)      { _mix2 = v01; }
    void setMixSub(float v01)       { _subLevel = v01; }
    void setMixNoise(float v01)     { _noiseLevel = v01; }
    void setBalance(float bal)      { _balance = bal; }        // -1..1
    void setCrossMod(float depth01) { _xmodDepth = depth01; }
    // X-MOD law (mix.xmod_type).  0 = JtXmod: the JT-8000 exponential law,
    // OSC1 rate × 2^(depth × 10 oct × OSC2) — unchanged, the default.
    // 1 = JpXmod: the JP-8000 law measured from JE-8086 captures (2026-10-24):
    // through-zero LINEAR FM by a fixed deviation, OSC1 Hz = f1 + 69.0 Hz ×
    // knob × OSC2 (independent of both oscillators' pitch); negative rate
    // runs OSC1 backwards; free-running (no lock); with sync on, the slave is
    // clocked by OSC1's unmodulated pitch and the depth × 0.623; no effect
    // on a SUPER SAW OSC1 (JP manual).  JtXmod keeps the OSC2-wrap lock.
    void setXmodType(int type)      { _xmodType = (type == 1) ? 1u : 0u; }
    int  xmodType() const           { return (int)_xmodType; }   // Voice routing law
    void setSyncEnabled(bool on)    { _sync = on; }
    // PWM law (mix.pwm_law): 0 = JtPwm (v1, default), 1 = JpPwm — the
    // measured JP-8000 50 % floor on pulse width + LFO.  See
    // OscCore::setJpPwmClamp.  Applies to both units, as on the JP.
    void setPwmLaw(int law)
    {
        const bool jp = (law == 1);
        _u[0].core.setJpPwmClamp(jp);
        _u[1].core.setJpPwmClamp(jp);
    }

    // --- Phase 3: PWM LFO (control plane, block boundaries) ---
    // This block's net LFO offset onto pulse width, split into TWO lanes
    // (G2, JP-8000 OSC Control 2 in SQR): the LFO1 part is scaled PER UNIT by
    // pwmScale (osc<n>.pwm_lfo1_depth) before it offsets that unit's width;
    // the common part (LFO2 + sequencer) is applied unscaled to both — the
    // JP-8000 only ever offered per-osc depth for LFO1.  With both scales at
    // their default 1.0 the sum equals the old single-lane value, so existing
    // patches and the render baseline are byte-identical.
    void setLfoPwm(float lfo1Part, float commonPart)
    {
        _lfoPwm1 = lfo1Part;
        _lfoPwmC = commonPart;
    }
    // osc<n>.pwm_lfo1_depth — how much of LFO1's PWM this unit receives (0..1).
    void setPwmLfo1Scale(int unit, float s) { _u[unit].pwmScale = s; }

    // --- Pass 7: pitch envelope (control plane, block boundaries) ---
    // This block's pitch-mod TARGET in semitones (the voice pushes env×depth
    // before render).  Stored as octaves; render() applies it on top of the
    // base pitch as a per-sample linear ramp through each unit's exponential-FM
    // input (2^(fmBuf·1.0)), so a fast pitch env shifts WITHOUT stepping the
    // frequency at block boundaries — the "non-zipped pitch" requirement.  v1
    // fed the pitch env through the audio-rate FM mixer; this is the same path.
    void setPitchModSemis(float semis) { _pitchModOct = semis * (1.0f / 12.0f); }

    // --- G1: JP-8000 "LFO1 & ENV Destination" (mix.pitch_mod_dest) ---
    // EXTRA pitch-mod target for OSC2 ALONE (semitones), on top of the common
    // term above.  The voice routes (LFO1-pitch + pitch-env) here when the
    // destination is "OSC2"; render() ramps it exactly like the common term
    // so OSC2-only vibrato is just as zipper-free.  0 (the default) costs one
    // compare per block — "do not calculate if not required".
    void setOsc2ExtraPitchSemis(float semis) { _pitchModOct2 = semis * (1.0f / 12.0f); }

    // Additive offset onto the cross-mod DEPTH (normalised, ±1 spans the
    // whole knob range).  The voice routes (LFO1-pitch + pitch-env)/7 st here
    // when the destination is "X-MOD" — the JP trick of sweeping FM depth
    // from the LFO/envelope.  Applied at block rate (a ±1-normalised step at
    // the LFO ceiling of 39 Hz moves ≪ 1 % of range per block, inaudible on
    // an FM DEPTH — unlike pitch, which is why pitch gets the ramp).
    void setXmodOffsetNorm(float x) { _xmodOffset = x; }

    // --- audio plane: WRITE one block of the mixed section ---
    void render(float* out, size_t n);

#ifdef JT_TESTING
    // This block's pitch-mod TARGET (semitones) and the offset actually applied
    // at the END of the previous block (octaves).  During a fast attack these
    // DIFFER — that gap IS the per-sample ramp that keeps pitch un-zipped.
    float debugPitchTargetSemis() const { return _pitchModOct * 12.0f; }
    float debugPitchAppliedOct()  const { return _pitchOctPrev; }
#endif

private:
    struct Unit {
        OscCore      core;
        SupersawOsc  ss;
        JpFeedbackOsc fbo;             // wave JFBK (2026-10-23)
        FeedbackComb comb;

        int   waveOption   = 1;        // table default: SAW
        float coarseSemis  = 0.0f;
        float fineCents    = 0.0f;
        float detuneSemis  = 0.0f;
        float freqDcSemis  = 0.0f;
        float ringGain     = 0.0f;
        float noteHz       = 440.0f;
        bool  pitchDirty   = true;
        // Phase 3: the knob's OWN shape DC, stored so the PWM LFO can offset
        // it each block without losing the base position (render() recombines
        // base + scaled LFO lanes; see setShapeDc/render()).
        float shapeDcBase  = 0.0f;
        // G2: this unit's share of LFO1's PWM (osc<n>.pwm_lfo1_depth).
        // 1.0 = the pre-split behaviour.
        float pwmScale     = 1.0f;

        bool isSupersaw() const { return waveOption == (int)Wave::Supersaw; }
        bool isJpFeedback() const { return waveOption == (int)Wave::JpFeedback; }
        // Waves with their own oscillator class and no single phase-wrap
        // export: excluded as sync master / X-MOD lock source, and JpXmod
        // leaves them alone (as the JP does for SUPER SAW).
        bool isOwnClass() const { return isSupersaw() || isJpFeedback(); }
        // ONE place that applies a SHAPE value (knob base + LFO lanes): the
        // OscCore width/morph, and JFBK's Harmonics (same 0..1 position).
        void setShape01(float s) { core.setShape(s); fbo.setHarmonics(s); }
        // exp2f ONCE per actual pitch change, fanned to both cores so a
        // wave switch mid-note lands on the identical frequency.
        void applyPitchIfDirty();
    };

    float nextNoise();                 // white noise for the noise source

    Unit  _u[2];

    // Member defaults mirror the TABLE defaults (v1 boot: BOTH oscillators
    // on at 0.787).  In the engine the store's boot dirty-application
    // overwrites these anyway; matching them keeps direct section use (host
    // tests, tools) consistent with a booted synth.
    float _mix1       = 0.787402f;
    float _mix2       = 0.787402f;
    float _subLevel   = 0.0f;
    float _noiseLevel = 0.0f;
    float _balance    = 0.0f;
    float _xmodDepth  = 0.0f;
    uint8_t _xmodType = 0;             // 0 JtXmod (default), 1 JpXmod
    bool  _sync       = false;

    // --- Pass 7 pitch-envelope modulation ---
    // _pitchModOct: this block's target offset (octaves), set by the voice.
    // _pitchOctPrev: the offset applied at the END of the previous block, i.e.
    // the ramp's start point — render() ramps prev→target across the 128
    // samples and never STEPS the pitch.  Both zero ⇒ no work, default patch
    // byte-identical to before this pass.
    float _pitchModOct  = 0.0f;
    float _pitchOctPrev = 0.0f;

    // --- G1 routed pitch (OSC2-only lane) + X-MOD depth offset ---
    // Same target/prev ramp pair as the common term, but applied to unit 1
    // alone.  Both zero (destination "OSC1+2", the default) ⇒ no extra work.
    float _pitchModOct2  = 0.0f;
    float _pitch2OctPrev = 0.0f;
    // Block-rate additive offset onto _xmodDepth (see setXmodOffsetNorm).
    float _xmodOffset    = 0.0f;

    // --- Phase 3 PWM-LFO modulation (two lanes, see setLfoPwm) ---
    // Both 0.0 is the common case (no LFO wired to PWM), and render() skips
    // the recompute entirely then — default patch stays byte-identical.
    float _lfoPwm1 = 0.0f;     // LFO1's part, scaled per unit by pwmScale
    float _lfoPwmC = 0.0f;     // LFO2 + sequencer part, unscaled
    // D-PWM-stick fix: true while a lane was non-zero last block, so the
    // first all-zero block still recomputes once and restores base widths.
    bool  _pwmWasLive = false;

    // --- sync+xmod circular-dependency break (JP-8000 F2 swap) ---
    // When SYNC and X-MOD are both active OSC1 (master) must render before
    // OSC2, but X-MOD feeds OSC2's output INTO OSC1 — so OSC1 uses OSC2's
    // PREVIOUS block, delayed one sample.  _xmodPrev holds last block's OSC2
    // output; _xmodTail is its final sample, used as sample 0 of the delayed
    // feed.  Only touched when OSC2 renders, so unsynced patches pay nothing
    // beyond the memcpy that keeps the buffer warm for the next synced block.
    float _xmodPrev[kBlockSize] = { 0.0f };
    float _xmodTail = 0.0f;

    // --- JpXmod sync clock (2026-10-25, sign-off 3a) ---
    // The JP resets OSC2 from OSC1's UNMODULATED pitch, so X-MOD never feeds
    // back into the sync.  A bare phase accumulator (one add + compare per
    // sample) mirrors OSC1's core phase/increment incl. the pitch ramp.  It
    // is re-seeded from the core when the JpXmod-sync path is entered, so it
    // costs nothing while unused.
    float _clkPhase = 0.0f;
    bool  _clkLive  = false;            // was the clock path used last block?

    // Sub oscillator: one phase + FastMath sine — too simple to justify a
    // third OscCore per voice.
    float _subPhase = 0.0f;
    float _subInc   = 0.0f;

    uint32_t _rng = 0x2F6E2B1u;        // noise source state
};

} // namespace JT
