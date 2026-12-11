// =============================================================================
// Voice.cpp — implementation (contracts in Voice.h)
// © 2026 Kris Bishop — MIT licensed.
// =============================================================================

#include "core/Voice.h"

#include "core/dsp/JpModLaw.h"   // JpXmod X-MOD routing factors (sign-off 4b)

#include <cmath>   // exp2f

namespace JT {

namespace {
// Applied-gain threshold below which a restart cannot click: -60 dBFS before
// kVoiceGain.  Above it, the strike is deferred behind a one-block fade.
constexpr float kAudibleRestartGain = 1.0e-3f;
} // namespace

void Voice::noteOn(uint8_t note, uint8_t velocity, float phaseRandom01)
{
    // STEAL FADE (Voice.h): a still-audible voice must reach silence before
    // startNote()'s phase / filter resets run, or they click.  Stash the
    // strike, fade this block, restart next block from render().
    if (_lastGain > kAudibleRestartGain) {
        _note        = note;   // updated NOW so a noteOff during the fade
                               // matches this voice in the allocator scan
        _pendNote    = note;
        _pendVel     = velocity;
        _pendPhase01 = phaseRandom01;
        _pendingRestart = true;
        _pendReleased   = false;   // fresh strike supersedes any earlier lift
        // The dying note's glide offset is meaningless (and the allocator has
        // already moved _baseHz for the NEW note's glide seed) — cancel it so
        // the fade block renders at the old note's settled pitch.
        _glideActive = false;
        _ampEnv.quickFade();       // one-block linear fade via the render ramp
        return;
    }

    // Silent voice: restart immediately (the common clean-strike path).
    // Clear any stale stash — a pending strike cannot outlive silence plus a
    // newer noteOn.
    _pendingRestart = false;
    _pendReleased   = false;
    startNote(note, velocity, phaseRandom01);
}

void Voice::startNote(uint8_t note, uint8_t velocity, float phaseRandom01)
{
    _note = note;

    // Equal temperament: A4 = MIDI 69 = 440 Hz.  exp2f is one FPU-friendly
    // call at note-on rate; the section derives per-unit offsets from it.
    const float hz = 440.0f * exp2f(((float)note - 69.0f) / 12.0f);

    // Glide seeding (v1 OscillatorBlock::noteOn, spec §4.1).  When armed with a
    // real rate and a valid previous pitch, slide FROM where we are (_baseHz)
    // toward the new note; otherwise jump straight to it.  The oscillators are
    // ALWAYS tuned to the true note Hz (hz) — glide is expressed as a semitone
    // OFFSET into the FM path (render()), never by retuning the cores, so it
    // stacks with env/LFO/bend and costs nothing once settled.
    // A normal strike always uses the PATCH glide rate: drop any override a
    // previous legato slide left behind (see legatoTo / _slideRate).
    _slideRate = 0.0f;
    if (_glideEnabled && _glideRate > 0.0f && _baseHz > 20.0f) {
        _glideTargetHz = hz;
        // A1 (retrigger continuity): if a slide is ALREADY in flight on this
        // voice, keep sliding from where the pitch actually is right now
        // (_glideCurrentHz) instead of snapping the start back to _baseHz.
        // This is the fix for the "note-off / repress mid-slide snaps to the
        // destination" bug: a mono legato return (VoiceAllocator retriggers
        // the held note) and a poly repress both re-enter startNote() while
        // _glideActive is still true — reseeding from _baseHz (already the
        // TARGET pitch) collapsed the glide to target->target (an instant
        // jump).  A genuinely FRESH strike (no active glide) still seeds from
        // _baseHz, which the allocator pre-seeds to the synth's last note in
        // poly (setGlideFromHz).  One branch, no new state.
        if (!_glideActive) {
            _glideCurrentHz = _baseHz; // fresh strike: start from previous pitch
        }                              // else: leave _glideCurrentHz untouched
        _glideActive = true;
    } else {
        _glideCurrentHz = _glideTargetHz = hz;
        _glideActive    = false;
    }
    _baseHz = hz;                       // true frequency the cores are tuned to

    // The allocator's phase random doubles as the section's seed source —
    // deterministic under test, decorrelated across voices in play.
    _oscs.noteOn(hz, (uint32_t)(phaseRandom01 * 16777216.0f) ^ ((uint32_t)note << 20));

    // Velocity sensitivity (Pass 8), ported verbatim from v1 VoiceBlock::noteOn.
    // v1 caches velocity 0..1 and derives three static per-note scalars.  These
    // reduce to the Pass 7 behaviour at the default knobs (all 0): amp = velNorm
    // linear, no filter/env velocity — so the default patch is byte-identical.
    const float velNorm = (float)velocity * (1.0f / 127.0f);

    // (1) amp: v1 osc amplitude = velNorm · [(1−sens)+sens·velNorm].  We fold
    // that whole product into _velGain (v2 applies gain at the mix, not per osc;
    // net gain is identical).  sens 0 → linear velNorm; sens 1 → velNorm².
    const float velAmpScale = (1.0f - _velAmpSens) + (_velAmpSens * velNorm);
    _velGain = velNorm * velAmpScale;
    // Accent (bass sequencer): extra amp gain on accented steps.  Skipped
    // entirely when 0 — keyboard notes and the default patch are untouched.
    if (_accentAmp > 0.0f) _velGain *= (1.0f + _accentAmp);

    // Fresh filter state per note: a stolen voice must not smear the
    // previous note's resonance tail into the new one.  The note number
    // also feeds key tracking (wired in Pass 6).
    // N1: retrigger() == reset() for every type except the JP-8000 modes,
    // which keep their resonator ringing across notes as the JE does.  Panic
    // / mode switch (hardKill) still clears everything.
    _filter.retrigger();
    _filter.noteOn(note);

    // (2) filter cutoff: v1 cutoffOct = sens·(velNorm−0.5)·3 (±1.5 oct bipolar,
    // neutral at velNorm 0.5).  Pushed as a per-note DC the filter adds to modOct
    // (independent of octaveControl, matching v1's base·2^offset).
    static constexpr float kVelFilterOctRange = 3.0f;  // v1 VoiceBlock constant
    _filter.setVelCutoffOffsetOct(_velFilterSens * (velNorm - 0.5f) * kVelFilterOctRange);

    // (3) filter-env depth: v1 envScale = (1−sens)+sens·velNorm scales the filter
    // env amount.  Pushed as a factor on the filter's envDC (1.0 = no scaling).
    // Accent adds filter-env DEPTH on top of the velocity scale (303 accent:
    // a brighter, snappier sweep).  Only audible when filter.env_amount != 0.
    float envScale = (1.0f - _velEnvSens) + (_velEnvSens * velNorm);
    if (_accentEnv > 0.0f) envScale *= (1.0f + _accentEnv);
    _filter.setEnvVelScale(envScale);

    _ampEnv.noteOn();
    _filterEnv.noteOn();   // gated with the note; drives cutoff, not gain
    _pitchEnv.noteOn();    // gated with the note; drives oscillator pitch
}

// ---------------------------------------------------------------------------
// LEGATO note change — see Voice.h.  Everything startNote() resets is left
// alone on purpose; only pitch-related state moves.
// ---------------------------------------------------------------------------
bool Voice::legatoTo(uint8_t note, float slideRate)
{
    // Only a held, sounding note can be moved legato.  A releasing voice is a
    // note the player has let go of; a pending restart has not started yet.
    if (!_ampEnv.isActive() || _ampEnv.isReleasing() || _pendingRestart) return false;

    _note = note;
    const float hz = 440.0f * exp2f(((float)note - 69.0f) / 12.0f);

    const bool forced = (slideRate > 0.0f);
    const bool glide  = forced || (_glideEnabled && _glideRate > 0.0f);
    if (glide && _baseHz > 20.0f) {
        // Same continuity rule as startNote (A1): an in-flight glide keeps
        // sliding from where the pitch IS, a settled one starts from _baseHz.
        if (!_glideActive) _glideCurrentHz = _baseHz;
        _glideTargetHz = hz;
        _glideActive   = true;
        _slideRate     = forced ? slideRate : 0.0f;
    } else {
        _glideCurrentHz = _glideTargetHz = hz;
        _glideActive    = false;
        _slideRate      = 0.0f;
    }
    _baseHz = hz;

    _oscs.retune(hz);        // no phase / noise / ramp reset
    _filter.noteOn(note);    // key tracking follows the new note (no reset)
    return true;
}

void Voice::noteOff()
{
    // Key lifted while the steal fade is still in flight (< 2.9 ms strike):
    // remember it — render() strikes the pending note then releases it, so
    // even the shortest re-strike speaks instead of vanishing or sticking.
    if (_pendingRestart) { _pendReleased = true; return; }
    _ampEnv.noteOff();
    _filterEnv.noteOff();
    _pitchEnv.noteOff();
}

void Voice::hardKill()
{
    _ampEnv.hardKill();
    _filterEnv.hardKill();
    _pitchEnv.hardKill();
    _filter.reset();
    _lastGain = 0.0f;
    // A panic / mode switch also drops any stashed strike — nothing may
    // resurrect after an emergency stop.
    _pendingRestart = false;
    _pendReleased   = false;
    // Cancel any in-flight glide so a reused voice starts clean (no residual
    // slide from the killed note's pitch).
    _glideActive = false;
}

void Voice::render(float* mixL, float* mixR, size_t n)
{
    // Steal-fade drain (Voice.h): the fade block has run (amp env parked
    // Idle at level 0, _lastGain ramped to 0) — fire the stashed strike NOW,
    // so this block is the new note's first.  All of startNote()'s resets
    // land at zero gain: inaudible by construction.  Total added latency is
    // exactly the one fade block.
    if (_pendingRestart && !_ampEnv.isActive()) {
        _pendingRestart = false;
        startNote(_pendNote, _pendVel, _pendPhase01);
        if (_pendReleased) {       // key already lifted during the fade:
            _pendReleased = false; // strike then release — the note still
            noteOff();             // speaks through its natural release
        }
    }

    // Mono voice into a stereo bus (Phase 1).  Pan/spread lands with the
    // Phase 2 OscSection.  Scratch lives on the stack: on the Teensy the
    // audio ISR stack is DTCM, exactly where hot buffers belong.
    float buf[kBlockSize];

    // Pitch envelope: one block-rate tick × depth (semitones), pushed to the
    // section BEFORE it renders so this block's oscillators are tuned to the
    // current env level.  The section applies it as a per-sample ramp through
    // the FM input, so even a 0 ms attack shifts pitch WITHOUT zipper (v1 fed
    // the pitch env through the audio-rate FM mixer — same smoothness).
    // When depth is 0 (the common case — most patches don't use it) we don't
    // even tick the env: "do not calculate if not required".  Still push a
    // target (env term + LFO term) so a just-disabled sweep ramps back to
    // base pitch rather than freezing.  Phase 3: the LFO pitch contribution
    // (already netted across both LFOs by SynthCore, spec Decision #3) is
    // summed in here rather than inside OscSection, which still receives
    // ONE total and stays a plain overwrite — no accumulator, no reset bugs.
    // The env LEVEL is kept separately so JtXmod's X-MOD routing can apply
    // the pre-5b linear depth to the same tick (see case 2 below).
    const float envLevel = (_pitchDepthSemis != 0.0f) ? _pitchEnv.tickBlock() : 0.0f;
    const float envTerm  = envLevel * _pitchDepthSemis;

    // Glide slew (v1 OscillatorBlock::update(), spec §4.1).  Advanced ONCE PER
    // BLOCK — this block-rate application is v1's documented ~128× "quirk",
    // preserved so preset glide-times feel identical.  Constant-ratio slide:
    // move a fixed FRACTION of the remaining distance each block.  Costs a
    // couple of ops only while a glide is in flight; 0 when settled (the common
    // case), honouring "do not calculate if not required".
    float glideSemis = 0.0f;
    if (_glideActive) {
        const float delta = _glideTargetHz - _glideCurrentHz;
        if (delta < 0.1f && delta > -0.1f) {   // |delta| < 0.1 Hz: snap & stop
            _glideCurrentHz = _glideTargetHz;
            _glideActive    = false;
            _slideRate      = 0.0f;           // override ends with its glide
        } else {
            // A forced legato slide (bass seq) carries its own rate; otherwise
            // the patch glide rate — the pre-legato expression, unchanged.
            const float rate = (_slideRate > 0.0f) ? _slideRate : _glideRate;
            _glideCurrentHz += delta * rate;
        }
        // Express the slide as a semitone offset the FM path applies on top of
        // the cores' true tuning (_baseHz): 12·log2(current/base), 0 when done.
        glideSemis = 12.0f * log2f(_glideCurrentHz / _baseHz);
    }

    // Pitch delivery (overwrite, no accumulator — spec §4.3 / the Phase 3
    // LFO decision pattern), split by G1 routing (mix.pitch_mod_dest):
    //   common = LFO2/seq lane + glide + bend — ALWAYS both oscs;
    //   routed = pitch env + LFO1 lane — steered like the JP-8000's
    //            "LFO1 & ENV Destination" (manual patch offset 0x18).
    // All three section targets are written EVERY block (plain overwrites,
    // ~free) so a destination change mid-note can never strand a stale
    // offset in an unselected lane — same "rebuilt from scratch" rule the
    // sequencer lanes follow.  Destination 0 collapses to exactly the old
    // single-total call, keeping the render baseline byte-identical.
    const float commonSemis = _lfoPitchSemis + glideSemis + _bendSemis;
    const float routedSemis = envTerm + _routedLfoSemis;
    switch (_pitchDest) {
        default:
        case 0:                                   // OSC1+2 — pre-G1 behaviour
            // Deliberately NOT commonSemis + routedSemis: floats are not
            // associative, and the render baselines were cut with the old
            // env + lfoTotal + glide + bend left-to-right order.  This
            // expression reproduces that order bit-for-bit (the inner
            // routed+common regroup can only differ when LFO1, LFO2 AND the
            // sequencer all drive pitch at once — no baseline does).
            _oscs.setPitchModSemis(
                envTerm + (_routedLfoSemis + _lfoPitchSemis)
                        + glideSemis + _bendSemis);
            _oscs.setOsc2ExtraPitchSemis(0.0f);
            _oscs.setXmodOffsetNorm(0.0f);
            break;
        case 1:                                   // OSC2 only
            _oscs.setPitchModSemis(commonSemis);
            _oscs.setOsc2ExtraPitchSemis(routedSemis);
            _oscs.setXmodOffsetNorm(0.0f);
            break;
        case 2:                                   // X-MOD depth
            _oscs.setPitchModSemis(commonSemis);
            _oscs.setOsc2ExtraPitchSemis(0.0f);
            if (_oscs.xmodType() == 1) {
                // JpXmod (sign-off 4b): the JP adds D(d)/18 knob steps to the
                // X-MOD knob for both LFO1 and the env (measured 2026-10-24).
                // The pitch lanes already carry the JP curve in semitones —
                // LFO1 = D/100, env = 2·D/100 — so each gets its own factor.
                _oscs.setXmodOffsetNorm(_routedLfoSemis * JpModLaw::kXmodNormPerLfoSemi
                                      + envTerm * JpModLaw::kXmodNormPerEnvSemi);
            } else {
                // JtXmod, unchanged: semitones of the PRE-5b linear laws ->
                // knob-normalised, full LFO1 depth (±7 st, kLfoPitchMaxSemis)
                // = ±1.0 = the whole cross-mod range.  Same operands and order
                // as before 5b, so these patches render bit-identically.
                const float linSemis = envLevel * _pitchDepthLinSemis + _routedLfoLinSemis;
                _oscs.setXmodOffsetNorm(linSemis * (1.0f / kLfoPitchMaxSemis));
            }
            break;
    }

    _oscs.render(buf, n);          // writes the mixed oscillator section

    // Filter envelope: one block-rate tick, pushed to the section BEFORE it
    // filters so this block's cutoff reflects the current env level (v1 fed
    // the filter env through the cutoff mod bus at block rate — same cadence).
    // Unipolar 0..1; the section applies sign/depth via filter.env_amount.
    _filter.setEnvLevel(_filterEnv.tickBlock());
    _filter.process(buf, n);

    // Block-rate envelope, per-sample linear ramp of the COMPOSITE gain
    // (env × velocity — Voice.h §ENVELOPE APPLICATION).  Ramping the product
    // means a retrigger's new velocity is glided across the block exactly
    // like the env level, never stepped.  kVoiceGain is constant, so it is
    // folded into the ramp endpoints — the hot loop stays at one multiply
    // per sample for the gain (one FEWER than before this fix).
    const float gainEnd = _ampEnv.tickBlock() * _velGain;
    const float g0      = _lastGain * kVoiceGain;
    const float g1      = gainEnd   * kVoiceGain;
    _lastGain = gainEnd;
    const float step = (g1 - g0) / (float)n;

    float gain = g0;
    for (size_t i = 0; i < n; ++i) {
        gain += step;
        const float s = buf[i] * gain;
        mixL[i] += s;
        mixR[i] += s;
    }
}

} // namespace JT
