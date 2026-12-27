// =============================================================================
// SynthCore.cpp — implementation (architecture in SynthCore.h)
// © 2026 Kris Bishop — MIT licensed.
// =============================================================================

#include "core/SynthCore.h"

#include <string.h>   // memset
#include <cmath>      // exp2f, fabsf, sinf/cosf (glide map now needs no powf)

#include "core/dsp/Curves.h"
#include "core/dsp/JpModLaw.h"   // JP LFO1 / pitch-env depth curve (sign-off 5b)
#include "core/dsp/JpLfoRate.h"  // JP LFO RATE law (lfo1/lfo2.rate_law = JpRate)
#include "core/dsp/JpEnvLaw.h"   // JP envelope time law (voice.env_law = JpEnv, sign-off 1a)
#include "gen/ParamTable.h"
#include "core/WavetableLib.h"

namespace JT {

// preenFM3 port: a stored byte cannot hold an exact interval, so a value
// close to a half semitone (not zero) is that half semitone.
static inline float snapHalfSemi(float semis, float tolerance)
{
    const float h = nearbyintf(semis * 2.0f) * 0.5f;
    return (h != 0.0f && fabsf(semis - h) < tolerance) ? h : semis;
}

namespace {
// v1 LFO_PITCH_MAX_SEMITONES · FM_SEMITONE_SCALE, already folded into v2's
// direct-semitone convention (spec §4): a unit-amplitude pitch LFO at full
// depth swings ±7 semitones.  Now lives in AudioConfig.h (kLfoPitchMaxSemis)
// because G1 routing needs it in Voice too.
} // namespace

SynthCore::SynthCore(ParameterStore& store, float* combPool, float* fxPool)
    : _store(store),
      _router(store),
      // Boot layout is Single mode: layer A owns the entire pool, layer B owns
      // nothing.  That is the pre-Performance arrangement exactly, which is why
      // a default patch renders byte-identically to the single-layer engine.
      _layers{ Layer(_voices, VoiceAllocator::kMaxVoices, 0x1234567u, 0x89ABCDEu),
               Layer(_voices + VoiceAllocator::kMaxVoices, 0, 0x2468ACEu, 0x13579BDu) }
{
    // Parameter smoothing bank: clears state and derives the two per-block
    // decay factors from SlewedValue.  Must run before any drain.
    initSlewBank();

    // Attach the caller-owned FX-chain delay pool (Phase 6).  Same ownership
    // model as reverb: PSRAM on Teensy, heap on host, null => inert.  The chain
    // stays disengaged (all stage-selectors OFF) until a param wires it up.
    _fx.begin(fxPool);

    // Slice the platform's pool across the 16 combs (voice-major).  A null
    // pool leaves every comb detached = feedback silently inert — legal,
    // but real builds should always provide it (see FeedbackComb.h for the
    // DTCM/OCRAM placement rationale).
    if (combPool != nullptr) {
        for (size_t v = 0; v < VoiceAllocator::kMaxVoices; ++v)
            for (int u = 0; u < 2; ++u)
                _voices[v].oscSection().attachCombStorage(
                    u, combPool + ((v * 2u) + (size_t)u)
                                * FeedbackComb::kDelaySamples);
    }
}

JT_COLD void SynthCore::disableExtmemPools()
{
    // begin(nullptr) is the engines' documented inert mode (the same one
    // host tests exercise when built without pools) — safe to re-enter.
    _fx.begin(nullptr);
}

// -----------------------------------------------------------------------------
// Note event ring — single producer (control), single consumer (audio).
// Head/tail are free-running uint32 counters masked into the ring, the
// classic SPSC pattern: producer touches only _head, consumer only _tail,
// so no RMW contention exists at all.
// -----------------------------------------------------------------------------

void SynthCore::pushEvent(uint8_t type, uint8_t a, uint8_t b)
{
    const uint32_t head = _head.load(std::memory_order_relaxed);
    const uint32_t tail = _tail.load(std::memory_order_acquire);
    if (head - tail >= kRingSize) {
        // Full: drop the incoming event and count it.  Preferable to
        // overwriting in-flight slots (torn events) or blocking (control
        // plane must never wait on the audio plane).
        ++_dropped;
        return;
    }
    _ring[head % kRingSize] = NoteEvent{ type, a, b };
    _head.store(head + 1, std::memory_order_release);
}

void SynthCore::pushRouted(uint8_t type, uint8_t a, uint8_t b, LayerMask dest)
{
    // Nothing queued when the mask is empty: a note on a channel neither layer
    // answers to costs one compare and disappears here, not in the audio plane.
    if (has(dest, LayerMask::A)) pushEvent(type, a, b);
    if (has(dest, LayerMask::B)) pushEvent(static_cast<uint8_t>(type | kEvLayerB), a, b);
}

// Channel 0 is not a MIDI channel.  It is the "I have no channel" sentinel a
// bring-up console or a test harness passes, and it means LAYER A — never
// "route it and see".  Routing it would send it through forChannel(), where it
// matches neither layer and vanishes: a caller with no channel would go silent
// the moment a user enabled Layer mode, which is a trap, not a feature.
static inline JT::LayerMask routeOrDefaultA(const JT::PerfRouter& r,
                                            uint8_t note, uint8_t channel,
                                            bool haveNote)
{
    if (channel == 0u) return JT::LayerMask::A;
    return haveNote ? r.forNote(note, channel) : r.forChannel(channel);
}

void SynthCore::noteOn(uint8_t note, uint8_t velocity, uint8_t channel1to16)
{
    pushRouted(kEvOn, note, velocity,
               routeOrDefaultA(_router, note, channel1to16, true));
}

void SynthCore::noteOff(uint8_t note, uint8_t channel1to16)
{
    // Routed identically to note-on.  It has to be: if the split point or the
    // mode moved between the two, the note-off would arrive at a layer that
    // never played the note and the original would hang.  That is a real risk
    // and it is NOT fixed here — see the note in drainNoteEvents.
    pushRouted(kEvOff, note, 0,
               routeOrDefaultA(_router, note, channel1to16, true));
}

void SynthCore::sustain(bool pedalDown, uint8_t channel1to16)
{
    pushRouted(kEvSustain, pedalDown ? 1 : 0, 0,
               routeOrDefaultA(_router, 0, channel1to16, false));
}

// Panic is never routed.  CC 120/123 must silence the instrument whatever the
// performance setup is — that is the v1 bug this redesign started with.
void SynthCore::allNotesOff() { pushRouted(kEvNotesOff, 0, 0, LayerMask::Both); }
void SynthCore::allSoundOff() { pushRouted(kEvSoundOff, 0, 0, LayerMask::Both); }

size_t SynthCore::activeVoices() const
{
    size_t n = 0;
    for (const Voice& v : _voices) if (v.isActive()) ++n;
    return n;
}

bool SynthCore::busy() const
{
    for (const Layer& l : _layers) {
        if (l.arp.enabled() && l.arp.heldCount() > 0) return true;
        if (l.bass.running()) return true;
    }
    return activeVoices() != 0;
}

bool SynthCore::isIdle() const
{
    if (busy()) return false;
    if (_flushing) return _tailElapsed >= _fx.flushSamples();
    if (!_fxEngaged) return true;
    return _tailElapsed >= _fx.tailSamples();
}

uint8_t SynthCore::activeVoiceMask() const
{
    uint8_t m = 0;
    for (size_t i = 0; i < VoiceAllocator::kMaxVoices; ++i)
        if (_voices[i].isActive()) m |= static_cast<uint8_t>(1u << i);
    return m;
}

// --- external MIDI clock producers (Phase 9) -------------------------------
// Called from the platform's realtime-byte handlers.  They ONLY store into the
// lock-free atomics; renderBlock's drainExternalClock() applies them next block
// in the audio plane.  bpm is clamped to TempoClock's 40..300 range at apply
// time; here we just carry it as BPM×1000 (0 sentinel = "no external tempo").
void SynthCore::setExternalBpm(float bpm)
{
    if (bpm < 1.0f) return;                       // ignore garbage / not-yet-locked
    const uint32_t milli = (uint32_t)(bpm * 1000.0f + 0.5f);
    _extBpmMilli.store(milli, std::memory_order_release);
}

void SynthCore::transportStart()
{
    _transportAction.store(kTransStart, std::memory_order_relaxed);
    _transportSeq.fetch_add(1, std::memory_order_release);
}

void SynthCore::transportStop()
{
    _transportAction.store(kTransStop, std::memory_order_relaxed);
    _transportSeq.fetch_add(1, std::memory_order_release);
}

void SynthCore::transportContinue()
{
    _transportAction.store(kTransContinue, std::memory_order_relaxed);
    _transportSeq.fetch_add(1, std::memory_order_release);
}

// --- external MIDI clock consumer (audio plane, top of renderBlock) --------
void SynthCore::drainExternalClock()
{
    // BPM: apply only while the shared clock's source is External, so an
    // incoming DAW clock drives the whole synth (LFOs + seq + arp) but a synth
    // left on Internal ignores stray clock bytes.  refreshSyncedLfos re-resolves
    // synced LFO rates just like a CLOCK_TEMPO edit.
    if (_clock.source() == TempoClock::kExtMidi) {
        const uint32_t milli = _extBpmMilli.load(std::memory_order_acquire);
        if (milli != 0) {
            const float bpm = (float)milli * 0.001f;
            if (bpm != _clock.bpm()) { _clock.setBpm(bpm); refreshSyncedRates(); }
        }
    }

    // Transport: apply the latest action if new since we last looked.  Start
    // resets the arp (and seq) to the downbeat; Stop silences the arp; Continue
    // resumes without a phase reset.  Gated on the source too — transport from a
    // DAW shouldn't reset a synth the user is driving from its own internal clock.
    const uint32_t seq = _transportSeq.load(std::memory_order_acquire);
    if (seq != _transportSeen) {
        _transportSeen = seq;
        if (_clock.source() == TempoClock::kExtMidi) {
            switch (_transportAction.load(std::memory_order_relaxed)) {
                case kTransStart:
                    for (Layer& lz : _layers) lz.arp.transportStart();
                    for (Layer& lz : _layers) lz.bass.transportStart();
                    _seq.reset();
                    break;
                case kTransStop:
                    for (Layer& lz : _layers) lz.arp.transportStop();
                    for (Layer& lz : _layers) lz.arp.allNotesOff();   // release held arp notes
                    // Bass: same contract as the arp — silence and forget the
                    // held keys (its tick emits the NoteOff next block).
                    for (Layer& lz : _layers) lz.bass.allNotesOff();
                    break;
                case kTransContinue:
                default:
                    break;                   // resume: nothing to reset
            }
        }
    }
}

// Pitch bend: split the 14-bit value across the event's two payload bytes
// (a = high 7 bits, b = low 7 bits) so it rides the existing 3-byte ring
// unchanged, then recombine in the drain (spec §4.3).
void SynthCore::pitchBend(uint16_t value14, uint8_t channel1to16)
{
    // J4: routed on the control plane like every other channel event; the
    // drain then applies it to each receiving layer with THAT layer's own
    // up / down ranges (L.bendSemis()).  Single mode routes to A only, which
    // is the only layer sounding there, so Single is unchanged.
    pushRouted(kEvBend, (uint8_t)((value14 >> 7) & 0x7F), (uint8_t)(value14 & 0x7F),
               routeOrDefaultA(_router, 0, channel1to16, false));
}

void SynthCore::modWheel(uint8_t value7, uint8_t channel1to16)
{
    pushRouted(kEvModWheel, (uint8_t)(value7 & 0x7F), 0,
               routeOrDefaultA(_router, 0, channel1to16, false));
}

// Glide time (ms) -> per-BLOCK slew fraction consumed by Voice::render.
//
// Voice advances the glide ONCE PER BLOCK, moving a fixed fraction `rate` of
// the remaining pitch distance each block (a geometric / constant-ratio slew).
// For that slew the wall-clock time to essentially arrive is
//     T_seconds ~= 1 / (rate * kBlocksPerSec)
// so to hit a chosen glide time we simply invert it:
//     rate = 1 / (T_seconds * kBlocksPerSec).
// Using kBlocksPerSec here divides out the once-per-block cadence explicitly —
// no hidden ~128x factor, the number below IS the felt time.  (Voice snaps the
// last <0.1 Hz, so the asymptotic tail never stalls the note.)
float SynthCore::glideRateFromMs(float ms)
{
    if (ms <= 0.0f) return 1.0f;             // instant jump
    const float rate = 1.0f / (ms * (1.0f / 1000.0f) * kBlocksPerSec);
    // Guard the fast end: a rate >= 1.0 would over-shoot the geometric step, so
    // clamp to an instant jump there.  (At 48 kHz / 128 a block is 2.67 ms, so
    // anything under ~2.7 ms is already "one block".)
    return (rate >= 1.0f) ? 1.0f : rate;
}

// GLIDE_TIME norm (0..1) -> glide time -> slew fraction.
//
// CURVE (changed, signed off 2026-10-17 — item 6): EXPONENTIAL in time,
//     ms = kGlideMinMs * (kGlideMaxMs / kGlideMinMs) ^ norm
// so every equal knob step multiplies the time by the same ratio and the short,
// musical end gets most of the travel:
//     norm 0.25 -> ~14 ms,  0.50 -> ~100 ms,  0.75 -> ~707 ms,  1.0 -> 5 s.
// The previous LINEAR map (2 ms + 4998 ms * norm) put 500 ms at 10 % of the
// knob, leaving the short glides almost unreachable.  CONSEQUENCE: a saved
// patch's glide.time now produces a SHORTER glide for every value below 1.0
// (same end points).  norm 0 is still a hard OFF.
//
// >>> To change the maximum glide time, edit kGlideMaxMs ONLY. <<<
float SynthCore::glideRateFromNorm(float norm)
{
    constexpr float kGlideMaxMs = 5000.0f;   // knob-max glide time, ms  <-- EDIT
    constexpr float kGlideMinMs = 2.0f;      // shortest slide (norm just above 0)

    if (norm <= 0.0f) return 1.0f;           // OFF: instant jump, as before

    // log2(max/min) folded at compile time; one exp2f per knob move.
    const float span = log2f(kGlideMaxMs / kGlideMinMs);
    const float ms   = kGlideMinMs * exp2f((norm > 1.0f ? 1.0f : norm) * span);
    return glideRateFromMs(ms);
}

void SynthCore::drainNoteEvents()
{
    uint32_t tail = _tail.load(std::memory_order_relaxed);
    const uint32_t head = _head.load(std::memory_order_acquire);
    while (tail != head) {
        const NoteEvent e = _ring[tail % kRingSize];

        // The layer was resolved on the control plane when this event was
        // queued (see pushRouted).  The audio plane only unpacks it — routing
        // here would read the store from the wrong context AND could disagree
        // with the routing a matching note-on already used.
        //
        // KNOWN GAP: if perf.mode / perf.split_note / the channels move while a
        // note is held, its note-off routes to a layer that never played it and
        // the note hangs.  Panic clears it, and the split-change path below
        // silences everything anyway; a held-note re-route is deliberately not
        // attempted here.
        Layer&        L    = _layers[(e.type & kEvLayerB) ? 1u : 0u];
        const uint8_t type = static_cast<uint8_t>(e.type & kEvTypeMask);
        switch (type) {
            case kEvOn:
                // Phase 9: when the arp is ENABLED, played notes are CONSUMED —
                // they feed the arp's held-note list and only the arp sounds
                // (classic behaviour, user-signed-off).  The arp itself drives
                // _alloc from its tick() in renderBlock.  When the arp is OFF
                // this whole branch is skipped and the note goes straight to the
                // allocator exactly as before (byte-identical default path).
                // Bass sequencer (bass-seq P2) is checked FIRST: while it is on
                // it consumes the keys (the newest held key is its transpose
                // root) and wins over the arp (decision 4a).  Off => the arp /
                // keyboard routing below is exactly as before.
                _tailElapsed = 0;
                _flushing = false;
                if (L.bass.enabled()) {
                    L.bass.noteOn(e.a, e.b);
                } else if (L.arp.enabled()) {
                    L.arp.noteOn(e.a, e.b);
                } else {
                    L.alloc.noteOn(e.a, e.b);
                }
                // v1's shared, global JP-8000 retrigger (spec §1.3): ANY
                // note-on restarts BOTH LFOs' delay ramps, not just the
                // voice that's stealing/reusing hardware.  Still fires under
                // the arp so LFO delay behaves the same whether or not the arp
                // is between the keys and the voices.
                L.lfo1.osc.retrigger();
                L.lfo2.osc.retrigger();
                // Phase 7: a note-on restarts the sequencer to step 0 when
                // SEQ_RETRIGGER is on (v1 SynthEngine.cpp:470) — phase-locks the
                // pattern to played notes.  Off => the running position is left
                // untouched (free-running clock).
                if (_seq.retrigger()) _seq.reset();
                break;
            case kEvOff:
                if      (L.bass.enabled()) L.bass.noteOff(e.a);
                else if (L.arp.enabled())  L.arp.noteOff(e.a);
                else                       L.alloc.noteOff(e.a);
                break;
            case kEvSustain:  L.alloc.sustain(e.a != 0);    break;
            case kEvNotesOff:
                // Panic clears BOTH the arp's held list and the voices, so a
                // DAW all-notes-off silences everything regardless of routing.
                L.arp.allNotesOff();
                L.bass.allNotesOff();
                L.alloc.allNotesOff();
                break;
            case kEvSoundOff:
                L.arp.allNotesOff();
                L.bass.allNotesOff();
                L.alloc.allSoundOff();
                _fx.flushDelay();
                _flushing = true;
                _tailElapsed = 0;
                break;
            case kEvModWheel:
                // JP-8000 authentic: the mod wheel is LFO2's master depth VCA.
                // Panel sets LFO2 rate + destination depths; the wheel scales
                // their combined output 0..1.  Wheel at rest -> LFO2 silent.
                //
                // Only wheelDepth is written here; whether it is actually
                // applied is gated by lfo2.wheelToLfo2 (LFO2_MOD_WHEEL param),
                // so a disarmed patch ignores the wheel entirely.  LFO1 is no
                // longer driven by the wheel (previous behaviour removed by
                // design — see LFO2_MOD_WHEEL).
                L.lfo2.wheelDepth = Curves::normFrom7bit(e.a);
                break;
            case kEvBend: {
                // Recombine the 14-bit value (raw form: 0..16383, centre 8192)
                // and convert to semitones with the current range, then push the
                // shared offset to every voice's FM path (spec §4.3).
                //
                // CONTRACT: pitchBend() takes the RAW value, so centre 8192 must
                // map to 0 st.  main.cpp converts the transports' centred wheel
                // (-8192..+8191) to this raw form with +8192 — see the long note
                // there about the recurring "centre plays sharp" bug.  The maths
                // below is numerically identical to v1's normalised=value/8192
                // applied to the centred value; it is NOT a behaviour change.
                //
                // Up and down use their own ranges (JP-8000 behaviour, 2026-10-31);
                // the position is stored so a later range change can re-apply it.
                const uint16_t value14 = (uint16_t)(((uint16_t)e.a << 7) | e.b);
                L.bendNorm = ((float)value14 - 8192.0f) / 8192.0f;   // -1..+1
                const float semis = L.bendSemis();
                for (Voice& v : L.voices()) v.setBendSemis(semis);
            } break;
            default:                                        break;
        }
        ++tail;
    }
    _tail.store(tail, std::memory_order_release);
}

// -----------------------------------------------------------------------------
// Parameter fan-out.  Engineering conversion happens HERE, exactly once per
// change (brief §4.3) — voices receive ready-to-use Hz/ms/levels and never
// see normalized values.
// -----------------------------------------------------------------------------

// =============================================================================
// Generic parameter smoothing
// =============================================================================
// Consumes ParamTable's smooth_ms, which until this existed was declared on 76
// parameters and read by nobody.  See the SlewBank comment in the header for
// the placement argument.
// =============================================================================

void SynthCore::initSlewBank()
{
    for (size_t i = 0; i < ParameterStore::kSlots; ++i) {
        _slew.cur[i]  = 0.0f;
        _slew.seen[i] = false;
    }
    _slew.nActive = 0;

    // Derive the two per-block decay factors FROM SlewedValue rather than
    // restating its maths here, so the ported class stays the single authority
    // on what a smooth_ms value means.  Only two distinct values exist in the
    // whole table (5 and 20), which is what makes the shared-coefficient
    // approach possible instead of one smoother object per slot.
    SlewedValue probe;
    probe.setSampleRate(kSampleRate);
    probe.setBlockSize((int)kBlockSize);
    for (int pass = 0; pass < 2; ++pass) {
        probe.setTimeMs(pass == 0 ? 5.0f : 20.0f);
        probe.reset(0.0f);
        probe.setTarget(1.0f);
        // One block from 0 toward 1 leaves exactly the decay factor behind.
        const float remaining = 1.0f - probe.tickBlock();
        (pass == 0 ? _slew.decayFast : _slew.decaySlow) = remaining;
    }
}

void SynthCore::routeParam(size_t slot, float target)
{
    const size_t  index = Params::paramOfSlot(slot);
    const uint8_t layer = Params::layerOfSlot(slot);
    const uint8_t ms    = Params::kParams[index].smoothMs;

    // Straight through when the table says step (smooth_ms 0), and ALSO on the
    // first write to a slot.  That first-write snap is deliberate: a patch load
    // must land on its values, not sweep into them from whatever the previous
    // patch left behind - which would be audible as the whole synth swooping on
    // every program change.
    if (ms == 0 || !_slew.seen[slot]) {
        _slew.cur[slot]  = target;
        _slew.seen[slot] = true;
        applyParam(index, target, layer);
        return;
    }

    if (target == _slew.cur[slot]) return;   // nowhere to go; stay quiet

    // Enrol in the active list if it is not already there.  Linear scan over at
    // most kMaxActive entries, only on an actual parameter change, never per
    // block and never per sample.
    for (uint8_t i = 0; i < _slew.nActive; ++i)
        if (_slew.active[i] == (uint16_t)slot) return;   // already gliding

    if (_slew.nActive < SlewBank::kMaxActive) {
        _slew.active[_slew.nActive++] = (uint16_t)slot;
        return;
    }

    // List full: more than kMaxActive parameters moving at once, which in
    // practice means automation rather than hands.  Apply this one immediately
    // rather than dropping it - a stepped parameter is a far smaller fault than
    // a parameter that silently never reaches its target.
    _slew.cur[slot] = target;
    applyParam(index, target, layer);
}

void SynthCore::tickSlewBank(const float* snap)
{
    if (_slew.nActive == 0) return;   // the common case: one compare per block

    uint8_t w = 0;                    // compacting write cursor
    for (uint8_t r = 0; r < _slew.nActive; ++r) {
        const uint16_t slot   = _slew.active[r];
        const size_t   index  = Params::paramOfSlot(slot);
        const uint8_t  layer  = Params::layerOfSlot(slot);
        const float    target = snap[slot];   // the store IS the target store

        const float decay = (Params::kParams[index].smoothMs >= 20)
                              ? _slew.decaySlow : _slew.decayFast;
        float cur = target + (_slew.cur[slot] - target) * decay;

        // Settle test mirrors SlewedValue::kSlewEps (1e-5, about -100 dB on a
        // 0..1 range).  Snapping the last sliver matters: without it the value
        // creeps forever, every block, and the parameter never leaves the
        // active list.
        if (fabsf(cur - target) < 1.0e-5f) {
            cur = target;                     // arrive exactly, then drop out
        } else {
            _slew.active[w++] = slot;         // still moving: keep it
        }

        _slew.cur[slot] = cur;
        applyParam(index, cur, layer);
    }
    _slew.nActive = w;
}

// -----------------------------------------------------------------------------
// C2 guard: fx.delay_time's engineering range lives in params.yaml, but the
// BUFFER that has to hold it is sized by FxChain::kDelayLen.  Those are two
// files in two repositories, and the old hardcoded `norm * 1500.0f` in
// applyParam was exactly what happens when nothing checks that they agree —
// a yaml edit would have silently clamped the top of the knob instead of
// failing.  This finds the descriptor at compile time and refuses to build on
// a mismatch.
//
// The linear scan is constexpr-only: it costs nothing at run time and lets the
// assert key on the ParamID rather than a table position that reorders every
// time a parameter is inserted above it.
namespace {
constexpr size_t constexprIndexOfParam(uint16_t id)
{
    for (size_t i = 0; i < Params::kParamCount; ++i)
        if (Params::kParams[i].id == id) return i;
    return static_cast<size_t>(-1);
}
constexpr size_t kFxDelayTimeIdx = constexprIndexOfParam(Params::ID::FX_DELAY_TIME);

static_assert(kFxDelayTimeIdx != static_cast<size_t>(-1),
              "fx.delay_time missing from the generated ParamTable");
static_assert(Params::kParams[kFxDelayTimeIdx].curve == Params::Curve::Log,
              "fx.delay_time must use a Log curve: applyParam feeds its "
              "engineering value straight to FxChain::setDelayTime, and the "
              "10..650 ms sweep is unusable on a linear knob");
static_assert(Params::kParams[kFxDelayTimeIdx].max <= FxChain::kMaxDelayMs,
              "fx.delay_time max exceeds the FxChain delay buffer — raise "
              "FxChain::kMaxDelayMs and kDelayLen together, and re-check the "
              "PsramArena budget in main.cpp");
static_assert(Params::kParams[kFxDelayTimeIdx].min >= FxChain::kMinDelayMs,
              "fx.delay_time min is below FxChain::kMinDelayMs");
}  // namespace

void SynthCore::applyParam(size_t index, float norm, uint8_t layer)
{
    using namespace Params;
    const ParamDesc& d = kParams[index];

    // Every voice fan-out below runs over ONE layer's slice.  Shared,
    // performance and global parameters always arrive with layer 0 (see
    // Params::layerOfSlot), so their handlers simply never look at L — and in
    // Single mode layer A owns the whole pool, which is why the fan-out is
    // identical to the pre-layer engine's.
    Layer& L = _layers[layer & 1u];

    // Engineering conversion happens once, here (brief §4.3).  Select-type
    // parameters need the option INDEX, not a raw engineering float.
    const float eng = Curves::toEngineering(d, norm);
    const int   opt = (int)Curves::toOptionIndex(d, norm);

    // Fan a per-unit setter across all voices: units 0/1 share handlers
    // because OSC1/OSC2 param blocks are index-shifted twins in the table.
    auto oscs = [&](int unit, auto&& fn) {
        for (Voice& v : L.voices()) fn(v.oscSection(), unit);
    };
    (void)L;   // some handlers are layer-agnostic; silence -Wunused for them

    // ---- Explicit per-step arrays (5 lanes x 16 steps) --------------------
    // Decoded ARITHMETICALLY from contiguous ParamID blocks rather than as 80
    // switch labels: the table guarantees the blocks are contiguous (the
    // generator refuses non-contiguous indices within a section), the branch
    // count stays flat, and adding a lane never touches this switch.
    //
    // These replaced a CURSOR idiom (a step_select parameter followed by a
    // value write).  One store slot cannot represent a sixteen-value pattern,
    // so patterns were never saved in a patch and never reached an editor.
    {
        const uint16_t id = d.id;
        if (id >= ID::SEQ_STEP_1 && id <= ID::SEQ_STEP_16) {
            _seq.setStepValue((int)(id - ID::SEQ_STEP_1),
                              (uint8_t)lroundf(norm * 127.0f));
            return;
        }
        if (id >= ID::SEQ_AUX_STEP_1 && id <= ID::SEQ_AUX_STEP_16) {
            _seq.setAuxStepValue((int)(id - ID::SEQ_AUX_STEP_1),
                                 (uint8_t)lroundf(norm * 127.0f));
            return;
        }
        if (id >= ID::ARP_STEP_ON_1 && id <= ID::ARP_STEP_ON_16) {
            L.arp.setStepOn((int)(id - ID::ARP_STEP_ON_1), norm >= 0.5f);
            return;
        }
        if (id >= ID::ARP_STEP_ACCENT_1 && id <= ID::ARP_STEP_ACCENT_16) {
            L.arp.setStepAccent((int)(id - ID::ARP_STEP_ACCENT_1), norm);
            return;
        }
        if (id >= ID::BASS_STEP_1 && id <= ID::BASS_STEP_32) {
            // Packed step override (BassSequencer.h): int 0..2047, 0 = generated.
            L.bass.setStepPacked((int)(id - ID::BASS_STEP_1),
                                 (uint16_t)lroundf(eng));
            return;
        }
        if (id >= ID::ARP_STEP_RATCHET_1 && id <= ID::ARP_STEP_RATCHET_16) {
            L.arp.setStepRatchet((int)(id - ID::ARP_STEP_RATCHET_1),
                                 1 + (int)lroundf(norm * 3.0f));
            return;
        }
    }

    switch (d.id) {
        // ------------- master / filter / amp env (Phase 1 set) -------------
        case ID::MASTER_VOLUME:    _masterTarget = eng; break;
        // Cutoff/resonance pass the NORM, not engineering Hz: the section
        // owns v1's per-type shape rows (fc range + res γ), so the knob
        // position is the canonical input — exactly what v1's CC was.
        case ID::FILTER_CUTOFF:
            // Both views of the knob travel: VA shapes the norm per type,
            // OBXa consumes the Hz (see FilterSection::setCutoff).
            //
            // Not smoothed here: smoothing is generic now and happens upstream
            // in the drain (see routeParam / tickSlewBank), so by the time this
            // runs `norm` is ALREADY the glided value.  Every case in this
            // switch gets that for free and none of them has to know about it.
            for (Voice& v : L.voices()) v.filter().setCutoff(norm, eng);
            break;
        case ID::FILTER_RESONANCE:
            for (Voice& v : L.voices()) v.filter().setResonanceNorm(norm);
            break;
        case ID::FILTER_ENGINE:
            for (Voice& v : L.voices()) v.filter().setEngine(opt);
            break;
        case ID::FILTER_VA_TYPE:
            for (Voice& v : L.voices()) v.filter().setVaType(opt);
            break;
        case ID::FILTER_MODE:
            for (Voice& v : L.voices()) v.filter().setObxaMode(opt);
            break;
        case ID::FILTER_OBXA_MULTIMODE:
            for (Voice& v : L.voices()) v.filter().setObxaMultimode(eng);
            break;
        case ID::FILTER_OBXA_XPANDER_MODE:
            for (Voice& v : L.voices()) v.filter().setObxaXpanderMode(opt);
            break;
        // Drive scales the signal INTO the VA topology so it meets that
        // section's output saturator harder.  There is deliberately NO output
        // compensation — the demo bank had none (AudioFilterVABank.cpp:334 is
        // a bare `x *= _drive`), and an earlier 1/√drive make-up here was
        // measured to turn drive into a fader on self-oscillation and nothing
        // else.  Level is allowed to rise with drive, as the demo's did.
        //
        // `eng` is the multiplier itself, not a norm: the table's range is
        // min 1 / max 4 linear, so this is literally 1.0 + 3.0×norm and the
        // knob's zero position is unity.
        //
        // Passing `eng` rather than `norm` is deliberate and load-bearing —
        // setDrive() tests for exact equality with 1.0f to decide whether the
        // drive path is active at all, and a norm would make that test fire on
        // the wrong end of the knob.
        //
        // No effect under the OBXa engine: the demo bank was VA-only, so OBXa
        // has no drive path here.  Safe to push unconditionally to every voice.
        case ID::FILTER_DRIVE:
            for (Voice& v : L.voices()) v.filter().setDrive(eng);
            break;
        // FILTER_OBXA_RES_MOD_DEPTH: resonance mod-bus depth (LFO/seq -> res),
        // consumed by the later mod wiring.
        case ID::ENV_AMP_ATTACK:
            for (Voice& v : L.voices()) {
                v.ampEnv().setAttackMs(eng);
                v.ampEnv().setJpAttackNorm(norm);   // JpEnv: same knob through the JP table
            }
            break;
        case ID::ENV_AMP_DECAY:
            for (Voice& v : L.voices()) {
                v.ampEnv().setDecayMs(eng);
                v.ampEnv().setJpDecayNorm(norm);   // JpEnv: same knob through the JP table
            }
            break;
        case ID::ENV_AMP_SUSTAIN:
            for (Voice& v : L.voices()) v.ampEnv().setSustain(eng);
            break;
        case ID::ENV_AMP_RELEASE:
            for (Voice& v : L.voices()) {
                v.ampEnv().setReleaseMs(eng);
                v.ampEnv().setJpReleaseNorm(norm);   // JpEnv: same knob through the JP table
            }
            break;
        case ID::ENV_AMP_ATTACK_CURVE:
            for (Voice& v : L.voices()) v.ampEnv().setAttackSlope(eng);
            break;
        case ID::ENV_AMP_DECAY_CURVE:
            for (Voice& v : L.voices()) v.ampEnv().setDecaySlope(eng);
            break;
        case ID::ENV_AMP_RELEASE_CURVE:
            for (Voice& v : L.voices()) v.ampEnv().setReleaseSlope(eng);
            break;

        // ------------- filter cutoff modulation (Pass 6) -------------------
        // Depths for the block-rate cutoff mod that FilterSection combines
        // (env + key track, scaled by octave control).  env_amount/key_track
        // are bipolar -1..+1 (eng already signed).  octave_control is a 0..1
        // knob in the table; v1 scaled its CC by ×10 to octaves
        // (SynthEngine FILTER_OCTAVE_CONTROL: o = norm × 10) — reproduced here.
        case ID::FILTER_ENV_AMOUNT:
            for (Voice& v : L.voices()) v.filter().setEnvAmount(eng);
            break;
        case ID::FILTER_KEY_TRACK:
            for (Voice& v : L.voices()) v.filter().setKeyTrackAmount(eng);
            break;
        case ID::FILTER_OCTAVE_CONTROL:
            for (Voice& v : L.voices()) v.filter().setOctaveControl(eng * 10.0f);
            break;

        // ------------- filter envelope (Pass 6) ----------------------------
        // Same EnvGen class as the amp env; destination is cutoff, not gain.
        case ID::ENV_FILTER_ATTACK:
            for (Voice& v : L.voices()) {
                v.filterEnv().setAttackMs(eng);
                v.filterEnv().setJpAttackNorm(norm);   // JpEnv: same knob through the JP table
            }
            break;
        case ID::ENV_FILTER_DECAY:
            for (Voice& v : L.voices()) {
                v.filterEnv().setDecayMs(eng);
                v.filterEnv().setJpDecayNorm(norm);   // JpEnv: same knob through the JP table
            }
            break;
        case ID::ENV_FILTER_SUSTAIN:
            for (Voice& v : L.voices()) v.filterEnv().setSustain(eng);
            break;
        case ID::ENV_FILTER_RELEASE:
            for (Voice& v : L.voices()) {
                v.filterEnv().setReleaseMs(eng);
                v.filterEnv().setJpReleaseNorm(norm);   // JpEnv: same knob through the JP table
            }
            break;
        case ID::ENV_FILTER_ATTACK_CURVE:
            for (Voice& v : L.voices()) v.filterEnv().setAttackSlope(eng);
            break;
        case ID::ENV_FILTER_DECAY_CURVE:
            for (Voice& v : L.voices()) v.filterEnv().setDecaySlope(eng);
            break;
        case ID::ENV_FILTER_RELEASE_CURVE:
            for (Voice& v : L.voices()) v.filterEnv().setReleaseSlope(eng);
            break;

        // ------------- pitch envelope (Pass 7) -----------------------------
        // Third EnvGen per voice; destination is oscillator pitch, applied as a
        // per-sample ramp through the FM input (non-zipped — see Voice/OscSection).
        // Depth is the table's bipolar -1..+1 knob.  Since 2026-10-25 (sign-off
        // 5b) it follows the JP-8000 curve measured on a JE-8086: full depth
        // = +47.6 st at note-on (JpModLaw::envPitchSemis).  The pre-5b linear
        // ±24 st value is still handed over for JtXmod's X-MOD routing only.
        case ID::ENV_PITCH_DEPTH: {
            const float jpSemis = JpModLaw::envPitchSemis(eng);
            for (Voice& v : L.voices()) {
                v.setPitchEnvDepthSemis(jpSemis);
                v.setPitchEnvDepthLinSemis(eng * 24.0f);
            }
            break;
        }
        case ID::ENV_PITCH_ATTACK:
            for (Voice& v : L.voices()) {
                v.pitchEnv().setAttackMs(eng);
                v.pitchEnv().setJpAttackNorm(norm);   // JpEnv: same knob through the JP table
            }
            break;
        case ID::ENV_PITCH_DECAY:
            for (Voice& v : L.voices()) {
                v.pitchEnv().setDecayMs(eng);
                v.pitchEnv().setJpDecayNorm(norm);   // JpEnv: same knob through the JP table
            }
            break;
        case ID::ENV_PITCH_SUSTAIN:
            for (Voice& v : L.voices()) v.pitchEnv().setSustain(eng);
            break;
        case ID::ENV_PITCH_RELEASE:
            for (Voice& v : L.voices()) {
                v.pitchEnv().setReleaseMs(eng);
                v.pitchEnv().setJpReleaseNorm(norm);   // JpEnv: same knob through the JP table
            }
            break;
        case ID::ENV_PITCH_ATTACK_CURVE:
            for (Voice& v : L.voices()) v.pitchEnv().setAttackSlope(eng);
            break;
        case ID::ENV_PITCH_DECAY_CURVE:
            for (Voice& v : L.voices()) v.pitchEnv().setDecaySlope(eng);
            break;
        case ID::ENV_PITCH_RELEASE_CURVE:
            for (Voice& v : L.voices()) v.pitchEnv().setReleaseSlope(eng);
            break;

        // ------------- velocity sensitivity (Pass 8) -----------------------
        // Three 0..1 knobs, consumed at the voice's NEXT noteOn (v1 applied all
        // three per-note in VoiceBlock::noteOn — static DC, not per-block).  eng
        // == norm here (Curve::Lin, 0..1).  amp-sens curves velocity→gain;
        // filter-sens/env-sens derive per-note filter DC (see Voice::noteOn).
        case ID::VELOCITY_AMP_SENS:
            for (Voice& v : L.voices()) v.setVelAmpSens(eng);
            break;
        case ID::VELOCITY_FILTER_SENS:
            for (Voice& v : L.voices()) v.setVelFilterSens(eng);
            break;
        case ID::VELOCITY_ENV_SENS:
            for (Voice& v : L.voices()) v.setVelEnvSens(eng);
            break;

        // ------------- oscillator units (Pass 4) ---------------------------
        // Engineering-unit scaling per the v1 CC-edge conversions, verified
        // in source: fine ±100 cents, detune ±12 st, freq DC ±24 st.
        case ID::OSC1_WAVE:            oscs(0, [&](OscSection& s, int u){ s.setWave(u, opt); }); break;
        case ID::OSC2_WAVE:            oscs(1, [&](OscSection& s, int u){ s.setWave(u, opt); }); break;
        case ID::OSC1_PITCH_OFFSET:    oscs(0, [&](OscSection& s, int u){ s.setPitchOffset(u, opt); }); break;
        case ID::OSC2_PITCH_OFFSET:    oscs(1, [&](OscSection& s, int u){ s.setPitchOffset(u, opt); }); break;
        case ID::OSC1_FINE_TUNE:       oscs(0, [&](OscSection& s, int u){ s.setFineTuneCents(u, eng * 100.0f); }); break;
        // preenFM3 port: the JP-8000 OSC2 fine tune spans +/-50 cents.
        case ID::OSC2_FINE_TUNE:       oscs(1, [&](OscSection& s, int u){ s.setFineTuneCents(u, eng * 50.0f); }); break;
        case ID::OSC1_DETUNE:          oscs(0, [&](OscSection& s, int u){ s.setDetuneSemis(u, eng * 12.0f); }); break;
        case ID::OSC2_DETUNE:          oscs(1, [&](OscSection& s, int u){ s.setDetuneSemis(u, snapHalfSemi(eng * 12.0f, 0.05f)); }); break;
        case ID::OSC1_FREQ_DC:         oscs(0, [&](OscSection& s, int u){ s.setFreqDcSemis(u, eng * 24.0f); }); break;
        case ID::OSC2_FREQ_DC:         oscs(1, [&](OscSection& s, int u){ s.setFreqDcSemis(u, snapHalfSemi(eng * 24.0f, 0.095f)); }); break;
        case ID::OSC1_SHAPE_DC:        oscs(0, [&](OscSection& s, int u){ s.setShapeDc(u, eng); }); break;
        case ID::OSC2_SHAPE_DC:        oscs(1, [&](OscSection& s, int u){ s.setShapeDc(u, eng); }); break;
        case ID::OSC1_SUPERSAW_DETUNE: oscs(0, [&](OscSection& s, int u){ s.setSupersawDetune(u, eng); }); break;
        case ID::OSC2_SUPERSAW_DETUNE: oscs(1, [&](OscSection& s, int u){ s.setSupersawDetune(u, eng); }); break;
        case ID::OSC1_SUPERSAW_MIX:    oscs(0, [&](OscSection& s, int u){ s.setSupersawMix(u, eng); }); break;
        case ID::OSC2_SUPERSAW_MIX:    oscs(1, [&](OscSection& s, int u){ s.setSupersawMix(u, eng); }); break;
        case ID::OSC1_RING_MIX:        oscs(0, [&](OscSection& s, int u){ s.setRingMix(u, eng); }); break;
        case ID::OSC2_RING_MIX:        oscs(1, [&](OscSection& s, int u){ s.setRingMix(u, eng); }); break;
        case ID::OSC1_FEEDBACK_AMOUNT: oscs(0, [&](OscSection& sec, int u){ sec.setFeedbackAmount(u, eng); }); break;
        case ID::OSC2_FEEDBACK_AMOUNT: oscs(1, [&](OscSection& sec, int u){ sec.setFeedbackAmount(u, eng); }); break;
        case ID::OSC1_FEEDBACK_MIX:    oscs(0, [&](OscSection& sec, int u){ sec.setFeedbackMix(u, eng); }); break;
        case ID::OSC2_FEEDBACK_MIX:    oscs(1, [&](OscSection& sec, int u){ sec.setFeedbackMix(u, eng); }); break;
        // JP-8000 FEEDBACK OSC amount (wave JFBK) — separate from the comb.
        case ID::OSC1_JFBK_FEEDBACK:   oscs(0, [&](OscSection& sec, int u){ sec.setJfbkFeedback(u, eng); }); break;
        case ID::OSC2_JFBK_FEEDBACK:   oscs(1, [&](OscSection& sec, int u){ sec.setJfbkFeedback(u, eng); }); break;
        // Arbitrary wavetables (AKWF): the two knobs bucket per v1's laws
        // (bank across 10 banks, index against the CURRENT bank's count),
        // and either change re-resolves the table pointer for all voices.
        case ID::OSC1_ARB_BANK:
            L.arbBank[0] = WavetableLib::bankFromNorm(norm);
            applyArbTable(0, layer);
            break;
        case ID::OSC2_ARB_BANK:
            L.arbBank[1] = WavetableLib::bankFromNorm(norm);
            applyArbTable(1, layer);
            break;
        case ID::OSC1_ARB_INDEX:
            L.arbIndex[0] = WavetableLib::indexFromNorm(norm, L.arbBank[0]);
            applyArbTable(0, layer);
            break;
        case ID::OSC2_ARB_INDEX:
            L.arbIndex[1] = WavetableLib::indexFromNorm(norm, L.arbBank[1]);
            applyArbTable(1, layer);
            break;

        // ------------- section mixer (Pass 4) -------------------------------
        case ID::MIX_OSC1:      for (Voice& v : L.voices()) v.oscSection().setMixOsc1(eng); break;
        case ID::MIX_OSC2:      for (Voice& v : L.voices()) v.oscSection().setMixOsc2(eng); break;
        case ID::MIX_SUB:       for (Voice& v : L.voices()) v.oscSection().setMixSub(eng); break;
        case ID::MIX_NOISE:     for (Voice& v : L.voices()) v.oscSection().setMixNoise(eng); break;
        case ID::MIX_BALANCE:   for (Voice& v : L.voices()) v.oscSection().setBalance(eng); break;
        case ID::MIX_CROSS_MOD: for (Voice& v : L.voices()) v.oscSection().setCrossMod(eng); break;
        case ID::MIX_OSC_SYNC:  for (Voice& v : L.voices()) v.oscSection().setSyncEnabled(eng >= 0.5f); break;
        // X-MOD law: 0 JtXmod (exponential, the default), 1 JpXmod (measured
        // JP-8000 through-zero linear FM).  See OscSection::setXmodType.
        case ID::MIX_XMOD_TYPE: for (Voice& v : L.voices()) v.oscSection().setXmodType(opt); break;
        // PWM law: 0 JtPwm (v1 5..95 % clamp, the default), 1 JpPwm (measured
        // JP-8000: width + LFO floored at 50 %).  See OscSection::setPwmLaw.
        case ID::MIX_PWM_LAW:   for (Voice& v : L.voices()) v.oscSection().setPwmLaw(opt); break;
        // G1: JP-8000 "LFO1 & ENV Destination" — the voice steers the
        // (LFO1-pitch + pitch-env) lane by this each block (Voice::render).
        case ID::MIX_PITCH_MOD_DEST:
            for (Voice& v : L.voices()) v.setPitchModDest((uint8_t)opt);
            break;
        // G2: per-osc share of LFO1's PWM (JP-8000 SQR Control 2).
        case ID::OSC1_PWM_LFO1_DEPTH: oscs(0, [&](OscSection& s, int u){ s.setPwmLfo1Scale(u, eng); }); break;
        case ID::OSC2_PWM_LFO1_DEPTH: oscs(1, [&](OscSection& s, int u){ s.setPwmLfo1Scale(u, eng); }); break;

        // ------------- LFO + modulation (Phase 3) --------------------------
        // Only the FOUR per-destination depths are wired (Decision #2,
        // docs/PHASE3_LFO_SPEC.md §3): master LFO*_DEPTH and LFO*_DESTINATION
        // were early ideas superseded by these independent amounts.
        // LFO1/2_SYNC (Phase 3 subsystem 2, PHASE3_BPMCLOCK_SPEC.md §6):
        // FREQ now only drives the oscillator while the LFO is Free — it
        // always updates freeHz so a later switch back to Free is exact
        // (Decision #6).  SYNC picks the branch via applyLfoRate.
        case ID::LFO1_WAVEFORM:     L.lfo1.osc.setWave(opt); break;
        case ID::LFO1_FREQ:
            // JtRate: freeHz = eng, as before (byte-identical).  JpRate: the
            // same knob position read through the measured JP curve.
            L.lfo1.freeNorm = norm;
            L.lfo1.freeHzJt = eng;
            L.lfo1.freeHz   = L.lfo1.jpRate ? JpLfoRate::hzFromNorm(norm) : eng;
            if (L.lfo1.syncMode == TempoClock::kFree) L.lfo1.osc.setRateHz(L.lfo1.freeHz);
            break;
        case ID::LFO1_RATE_LAW:
            // Re-resolve the free rate from the stored knob position; a
            // synced LFO keeps its division (applyLfoRate picks the branch).
            L.lfo1.jpRate = (opt == 1);
            L.lfo1.freeHz = L.lfo1.jpRate ? JpLfoRate::hzFromNorm(L.lfo1.freeNorm)
                                          : L.lfo1.freeHzJt;
            applyLfoRate(L.lfo1);
            break;
        case ID::LFO1_SYNC:
            L.lfo1.syncMode = opt;
            applyLfoRate(L.lfo1);
            break;
        case ID::LFO1_DELAY:
            // JtEnv: linear delay ramp over 0..4 s.  JpEnv: the same knob position
            // is the JP LFO1 FADE time through the JP envelope table (both kept,
            // so switching voice.env_law is lossless).
            L.lfo1.osc.setDelayMs(eng * 4000.0f);
            L.lfo1.osc.setJpFadeCoef(JpEnvLaw::blockCoef(JpEnvLaw::tauFromNorm(norm)));
            break;
        case ID::LFO1_PITCH_DEPTH:  L.lfo1.depthPitch  = eng; break;
        case ID::LFO1_FILTER_DEPTH: L.lfo1.depthFilter = eng; break;
        case ID::LFO1_PWM_DEPTH:    L.lfo1.depthPwm    = eng; break;
        case ID::LFO1_AMP_DEPTH:    L.lfo1.depthAmp    = eng; break;

        case ID::LFO2_WAVEFORM:     L.lfo2.osc.setWave(opt); break;
        case ID::LFO2_FREQ:
            // Same law handling as LFO1_FREQ (lfo2.rate_law).
            L.lfo2.freeNorm = norm;
            L.lfo2.freeHzJt = eng;
            L.lfo2.freeHz   = L.lfo2.jpRate ? JpLfoRate::lfo2HzFromNorm(norm) : eng;
            if (L.lfo2.syncMode == TempoClock::kFree) L.lfo2.osc.setRateHz(L.lfo2.freeHz);
            break;
        case ID::LFO2_RATE_LAW:
            L.lfo2.jpRate = (opt == 1);
            L.lfo2.freeHz = L.lfo2.jpRate ? JpLfoRate::lfo2HzFromNorm(L.lfo2.freeNorm)
                                          : L.lfo2.freeHzJt;
            applyLfoRate(L.lfo2);
            break;
        case ID::LFO2_SYNC:
            L.lfo2.syncMode = opt;
            applyLfoRate(L.lfo2);
            break;
        case ID::LFO2_DELAY:       L.lfo2.osc.setDelayMs(eng * 4000.0f); break;
        case ID::LFO2_PITCH_DEPTH:  L.lfo2.depthPitch  = eng; break;
        case ID::LFO2_FILTER_DEPTH: L.lfo2.depthFilter = eng; break;
        case ID::LFO2_PWM_DEPTH:    L.lfo2.depthPwm    = eng; break;
        case ID::LFO2_AMP_DEPTH:    L.lfo2.depthAmp    = eng; break;
        case ID::LFO2_MOD_WHEEL:
            // Toggle: arm/disarm the mod-wheel -> LFO2 master-depth routing.
            // eng is 0/1 (toggles compare >= 0.5f project-wide).
            L.lfo2.wheelToLfo2 = (eng >= 0.5f);
            break;

        // ------------- internal BPM clock (Phase 3 subsystem 2) ------------
        // CLOCK_TEMPO only changes the internal BPM on an actual knob edit
        // (no per-block clock refresh — Decision #5): re-resolve both LFOs'
        // synced rates right here, once.  CLOCK_CLOCK_SOURCE is stored for
        // forward-compat with the external-clock pass but is INERT this
        // pass (Decision #2) — internal BPM keeps driving regardless of the
        // selection; refreshSyncedRates() here is a harmless no-op while
        // Internal (source doesn't feed freqForMode) and keeps behaviour
        // correct once External lands.
        case ID::CLOCK_TEMPO:
            _clock.setBpm(eng);
            refreshSyncedRates();
            break;
        case ID::CLOCK_CLOCK_SOURCE:
            _clock.setSource(opt);   // kExtMidi accepted but inert (Decision #2)
            refreshSyncedRates();
            break;

        // ------------- performance / layering ------------------------------
        // These decide how the 8-voice pool is CUT between the two layers.
        // Only the cut is handled here: which layer a note reaches is settled
        // on the control plane by PerfRouter, before the event is queued.
        //
        // Both handlers funnel into repartitionVoices(), which no-ops unless
        // the cut actually moves — perf.* re-applies on every patch load and
        // an unconditional repartition would hard-kill sounding voices each
        // time a patch was recalled.
        case ID::PERF_MODE:
        case ID::PERF_VOICE_SPLIT:
            repartitionVoices();
            break;

        // perf.split_note and the two channel assignments have NO engine
        // consumer by design: PerfRouter reads them straight from the store at
        // routing time.  Listed explicitly rather than left to fall through
        // 'default', so that reading this switch tells you they are handled
        // and not forgotten — which is exactly how all seven perf.* params
        // came to be silently discarded in the first place.
        case ID::PERF_BALANCE:
            // Stored raw; the gain law and the per-sample ramp live in
            // renderBlock, so a balance sweep is smoothed once, in one place.
            _balance = eng;
            break;

        case ID::PERF_MIDI_CHANNEL_A:
        case ID::PERF_MIDI_CHANNEL_B:
        case ID::PERF_SPLIT_NOTE:
        case ID::PERF_EDIT_TARGET:      // editor-only: never engine state
            break;

        // ------------- performance (Phase 4, ParamTable §11) ---------------
        // Glide, poly/mono/unison, unison detune, bend range, amp level.
        // Details + v1 provenance in docs/PHASE4_PERFORMANCE_SPEC.md.
        case ID::GLIDE_ENABLE:
            // Toggle: eng is 0/1.  Fans to every voice (glide is per-voice).
            for (Voice& v : L.voices()) v.setGlideEnabled(eng >= 0.5f);
            break;
        case ID::GLIDE_TIME: {
            // Table row is a NORM knob (0..1); map with v1's log ms law then
            // v1's 1/samples rate (block-rate quirk preserved — see helper).
            const float rate = glideRateFromNorm(norm);
            for (Voice& v : L.voices()) v.setGlideRate(rate);
        } break;
        case ID::VOICE_LEGATO:
            // Legato switch (decision 8): Mono/Unison pitch-only note changes.
            // Off is the v1 retrigger behaviour, so the default is unchanged.
            L.alloc.setLegato(norm >= 0.5f);
            break;
        case ID::VOICE_POLY_MODE:
            // opt is the frozen index 0/1/2 == PolyMode Poly/Mono/Unison; the
            // allocator kills sounding voices on an actual change (v1 parity).
            L.alloc.setPolyMode((PolyMode)opt);
            break;
        case ID::VOICE_UNISON_DETUNE:
            L.alloc.setUnisonDetune(eng);            // 0..1; re-spreads if Unison
            break;
        case ID::VOICE_ENV_LAW: {
            // JtEnv (0) / JpEnv (1), sign-off 1a.  One switch for the amp, filter
            // and pitch envelopes and the LFO1 fade, as the JP has one table for
            // all of them.  Each envelope already holds both laws' settings, so
            // this only flips the model; a note in flight continues from its
            // current level under the new law.
            const bool jp = (opt == 1);
            for (Voice& v : L.voices()) {
                v.ampEnv().setJpLaw(jp);
                v.filterEnv().setJpLaw(jp);
                v.pitchEnv().setJpLaw(jp);
            }
            L.lfo1.osc.setJpFade(jp);
        } break;
        case ID::VOICE_BEND_RANGE:
        case ID::VOICE_BEND_RANGE_DOWN:
        {
            // eng arrives already in 0..24 st (table range) — v1 clamped to
            // PITCH_BEND_MAX_SEMITONES(24); the table bounds guarantee it.
            // BEND_RANGE is the UP range, BEND_RANGE_DOWN the DOWN range.
            if (d.id == ID::VOICE_BEND_RANGE) L.bendRange     = eng;
            else                              L.bendRangeDown = eng;
            // Re-apply the HELD bend with the new range.  Before 2026-10-31 the
            // range was only read when the next bend message arrived, so a
            // range edit under a held wheel kept the old pitch (scene 19).
            // One multiply + one store per voice, on a parameter edit only.
            const float semis = L.bendSemis();
            for (Voice& v : L.voices()) v.setBendSemis(semis);
        } break;
        case ID::VOICE_AMP_LEVEL:
            // v1 AMP_MOD_FIXED_LEVEL: the DC BASE of the VCA-mod signal (spec
            // §1.4).  Replaces the hardcoded 1.0 base in renderBlock's
            // ampMulTarget; LFO tremolo still adds on top.  Default 1.0 = unity.
            L.ampFixedLevel = eng;
            break;

        // ---------------- [9] Per-patch FX chain (Phase 6) ----------------
        // Norm→engineering mappings reproduce v1 SynthEngine.cpp:2055-2137
        // EXACTLY (spec §1.3 / §4).  Stage-selector params (drive/mod/delay
        // effect) also recompute the engaged-gate so renderBlock knows whether
        // to run the chain at all (Q6).
        //
        // Tone (JP law, 2026-10-23 sign-off 1a-5a): JP panel steps -64..+63,
        // default 0 = flat.  The step is taken from NORM, not eng, using the
        // same lattice the generator's int display uses (min + round(norm *
        // (max-min))), so it is correct whether the table range is the new
        // -64..+63 or the old -1..+1 (norm 0.5 -> step 0 either way).
        // Tone off-centre engages the chain by itself, so re-gate (sign-off a).
        case ID::FX_BASS_GAIN:
            _fx.setBassStep((int)floorf(norm * 127.0f + 0.5f) - 64);
            recomputeFxEngaged(); break;
        case ID::FX_TREBLE_GAIN:
            _fx.setTrebleStep((int)floorf(norm * 127.0f + 0.5f) - 64);
            recomputeFxEngaged(); break;
        case ID::FX_DRIVE:          // Amount 0..1 (2026-10-24, was Select D-1)
            _fx.setDriveAmount(eng); recomputeFxEngaged(); break;
        case ID::FX_MOD_EFFECT:                               // Q3: opt-1 = v1 ModEffectType
            _fx.setModEffect(opt - 1); recomputeFxEngaged(); break;
        case ID::FX_MOD_MIX:
            _fx.setModMix(norm); break;
        case ID::FX_MOD_RATE:
            _fx.setModRate(norm * 20.0f); break;             // 0..20 Hz (0 = preset)
        case ID::FX_MOD_FEEDBACK:                            // D-5: norm 0 = use preset (-1)
            _fx.setModFeedback(norm <= 0.0f ? -1.0f : norm * 0.99f); break;
        case ID::FX_DELAY_EFFECT:                            // Q3: opt-1 = v1 DelayEffectType
            _fx.setDelayEffect(opt - 1); recomputeFxEngaged(); break;
        case ID::FX_DELAY_TIME:
            // T2: this knob is now the FREE-RATE FALLBACK only — it is applied
            // through applyDelayTime(), which ignores it whenever a division is
            // selected.  Storing it unconditionally (rather than skipping the
            // write while synced) is what lets the knob keep its value across a
            // sync-on/sync-off round trip, the same contract lfo*.free_hz has.
            //
            // C2: the scale used to be a hardcoded `norm * 1500.0f` here, a
            // silent duplicate of FxChain::kMaxDelayMs that no compiler could
            // keep in step.  The range now lives in params.yaml as a Log curve
            // (10 .. 650 ms) and `eng` is already the converted value — see
            // the static_assert below, which fails the build if the two ever
            // disagree again.
            _fxDelayFreeMs = eng; applyDelayTime(); break;
        case ID::FX_DELAY_MIX:
            _fx.setDelayMix(norm); break;                    // D-6: 0..1, no phase invert
        case ID::FX_DELAY_FEEDBACK:                          // D-5
            _fx.setDelayFeedback(norm <= 0.0f ? -1.0f : norm * 0.99f); break;
        case ID::FX_DELAY_SYNC:
            // Ledger D-13 (T2), which also settles the delay half of D-6.
            // NOTE the old comment here cited "D-2 (Phase 3 deferral list)";
            // that is a DIFFERENT list from DEFERRALS_LEDGER.md, where D-2 is
            // the arp playhead consumer.  See ledger D-19 on the collision.
            //
            // Option index into the shared timing_mode set == TempoClock::Mode;
            // 0 (Free) falls back to the fx.delay_time knob.
            _fxDelaySyncMode = opt; applyDelayTime(); break;
        // ---- D4 tape engine.  All inert while the engine is Digital. --------
        case ID::FX_DELAY_ENGINE:
            _fx.setDelayEngine(opt); break;
        case ID::FX_DELAY_TONE:
            _fx.setDelayTone(eng); break;                    // Hz, log curve
        case ID::FX_DELAY_SAT:
            _fx.setDelaySat(norm); break;
        case ID::FX_DELAY_WOW:
            _fx.setDelayWow(norm); break;
        case ID::FX_DELAY_WOW_RATE:
            _fx.setDelayWowRate(eng); break;                 // Hz, log curve
        case ID::FX_DELAY_FLUTTER:
            _fx.setDelayFlutter(norm); break;
        case ID::FX_DRY_MIX:
            _fx.setDryMix(norm); break;
        case ID::FX_JPFX_MIX:
            _fx.setJpfxMix(norm); break;

        // ---------------- [13] Step sequencer (Phase 7) ----------------
        // Norm→engineering mappings reproduce v1 SynthEngine.cpp:2504-2600
        // EXACTLY (spec §1.3 / §4).  Sequencer is disabled by default, so none
        // of this perturbs the default patch (Q4 guard test proves it).
        case ID::SEQ_ENABLE:
            _seq.setEnabled(norm >= 0.5f); break;
        case ID::SEQ_STEPS:
            _seq.setStepCount(1 + (int)lroundf(norm * 15.0f)); break;   // 1..16
        case ID::SEQ_GATE_LENGTH:
            _seq.setGateLength(norm); break;
        case ID::SEQ_SLIDE:
            _seq.setSlide(norm); break;
        case ID::SEQ_DIRECTION:
            _seq.setDirection((SeqDir)opt); break;                      // 0..3
        case ID::SEQ_DESTINATION:
            _seq.setDestination((SeqDest)opt); break;                   // 0..4
        case ID::SEQ_DEPTH:
            _seq.setDepth(eng); break;                                  // table bipolar -1..+1
        case ID::SEQ_RETRIGGER:
            _seq.setRetrigger(norm >= 0.5f); break;
        case ID::SEQ_RATE:
            // 0.02..50 Hz, logarithmic.  Widened from 0.1..20 Hz, which could
            // reach NEITHER synced extreme (1/32 @ 300 BPM = 40 Hz; 4 bars @
            // 40 BPM = 0.0417 Hz), so switching sync off lost range at both
            // ends.  exp2f rather than powf: same curve, cheaper call.
            // log2(50 / 0.02) = 11.2877124.
            _seq.setRate(StepSequencer::kFreeHzMin * exp2f(norm * 11.2877124f));
            break;
        case ID::SEQ_TIMING_MODE:
            // D-1 closed: option index == TempoClock::Mode.  Resolved once here
            // against the shared clock; refreshSyncedRates() re-resolves on any
            // later BPM/source change.  Free (0) falls back to SEQ_RATE.
            _seq.setTimingMode(opt, _clock);
            break;
        // SEQ_STEP_SELECT / SEQ_STEP_VALUE and their aux twins are RETIRED.
        // ParamIDs are permanent so the rows stay in the table, but the engine
        // ignores them: the explicit SEQ_STEP_n / SEQ_AUX_STEP_n arrays decoded
        // above are the only step path now.  Falling through to `default`
        // consumes them silently, which is what a retired row should do.
        case ID::SEQ_STEP_BIPOLAR:
            _seq.setStepBipolar(norm >= 0.5f); break;
        case ID::SEQ_AUX_BIPOLAR:
            _seq.setAuxBipolar(norm >= 0.5f); break;

        // ---- Aux lane (Stage B).  Shares the gate lane's clock; carries its
        //      own dest/depth/steps.  Stage B routes None+Filter; Pan/Delay
        //      All six destinations are wired: None, Filter, Pan, DelaySend,
        //      Tone (the +/-6 dB EQ tilt) and Drive (saturator input gain). ----
        case ID::SEQ_AUX_DESTINATION:
            _seq.setAuxDestination((SeqAuxDest)opt); break;             // 0..5
        case ID::SEQ_AUX_DEPTH:
            _seq.setAuxDepth(eng); break;                              // table bipolar -1..+1

        // ------------- Arpeggiator (ParamTable section 17) -----------------
        // Independent clock, shared BPM.  ARP_ENABLE off by default => notes go
        // straight to _alloc and tick() early-returns => byte-identical.  The
        // three step LANES arrive through the explicit ARP_STEP_ON_n /
        // _ACCENT_n / _RATCHET_n arrays decoded above; ARP_STEP_SELECT and the
        // three cursor writes are RETIRED and fall through to `default`.
        // Rate reuses the shared 12-entry timing set; ARP_RATE opt 0 (Free)
        // falls back to ARP_FREE_HZ.
        case ID::ARP_ENABLE: {
            // Toggling the arp re-routes where held keys go, so the SIDE that
            // is losing them must be cleared or its voices hang: a key pressed
            // before the toggle sends its note-off to the other side, which
            // never knew about it.
            const bool on = (norm >= 0.5f);
            // While the bass sequencer owns the keys the arp is dormant: its
            // value is only stored, no key rerouting happens (decision 4a).
            if (on != L.arp.enabled() && !L.bass.enabled()) {
                if (on) L.alloc.allNotesOff();   // keys move keyboard -> arp
                else    L.arp.allNotesOff();     // keys move arp -> keyboard
            }
            L.arp.setEnabled(on);
            break;
        }
        case ID::ARP_MODE:
            L.arp.setMode((ArpMode)opt); break;                         // 0..6
        case ID::ARP_OCTAVES:
            L.arp.setOctaves(1 + opt); break;                           // opt 0..3 -> 1..4
        case ID::ARP_LATCH:
            L.arp.setLatch(norm >= 0.5f); break;
        case ID::ARP_RATE:
            // opt is the TempoClock::Mode index (0==Free).  The arp IS tempo-
            // synced (freqForMode is sufficient — unlike the seq's D-1 defer).
            L.arp.setRateMode(opt); break;
        case ID::ARP_FREE_HZ:
            // Engine exp-maps over Arpeggiator::kFreeHzMin..kFreeHzMax
            // (0.02..50 Hz), chosen to cover the synced extremes.
            L.arp.setFreeHz(norm); break;
        case ID::ARP_GATE_LENGTH:
            L.arp.setGateLength(norm); break;
        case ID::ARP_SWING:
            L.arp.setSwing(norm); break;
        case ID::ARP_STEP_COUNT:
            L.arp.setStepCount(1 + (int)lroundf(norm * 15.0f)); break;  // 1..16

        // ------------- Bass sequencer (ParamTable section 18) --------------
        // Note source #3.  bass.enable defaults Off => keys route as before and
        // tick() is one bool test.  The 32 bass.step_n overrides are decoded
        // arithmetically above, with the other step arrays.
        case ID::BASS_ENABLE: {
            const bool on = (opt >= 1);                 // on_off select: 0 Off, 1 On
            if (on != L.bass.enabled()) {
                // Keys move between owners: clear the side LOSING them, or a key
                // held across the switch sends its note-off to an owner that
                // never saw its note-on and the voice hangs (arp rule).
                if (on) { L.alloc.allNotesOff(); L.arp.allNotesOff(); }
                else    { L.bass.allNotesOff(); }       // its tick releases the note
            }
            L.bass.setEnabled(on);
            break;
        }
        case ID::BASS_LATCH:     L.bass.setLatch(norm >= 0.5f); break;
        case ID::BASS_TIMING:    L.bass.setTimingMode(opt, _clock); break;
        case ID::BASS_FREE_HZ:
            // Same exponential 0..1 -> 0.02..50 Hz law as arp.free_hz.
            L.bass.setFreeHz(BassSequencer::kFreeHzMin
                             * exp2f(norm * log2f(BassSequencer::kFreeHzMax
                                                  / BassSequencer::kFreeHzMin)));
            break;
        case ID::BASS_LENGTH:    L.bass.setLength((int)lroundf(eng)); break;   // 1..32
        case ID::BASS_DIRECTION: L.bass.setDirection((BassDir)opt); break;
        case ID::BASS_SCALE:     L.bass.setScale((BassScale)opt); break;
        case ID::BASS_RANGE:     L.bass.setRange((int)lroundf(eng)); break;    // 1..15
        case ID::BASS_GATE_LENGTH: L.bass.setGateLength(eng); break;           // 0.1..0.9
        case ID::BASS_DENSITY:   L.bass.setDensity(eng); break;
        case ID::BASS_ACCENT:    L.bass.setAccentAmount(eng); break;
        case ID::BASS_SLIDE:     L.bass.setSlideAmount(eng); break;
        case ID::BASS_OCTAVE:    L.bass.setOctaveAmount(eng); break;
        case ID::BASS_SEED:      L.bass.setSeed((uint16_t)lroundf(eng)); break;
        case ID::BASS_MUTATION:  L.bass.setMutation((uint16_t)lroundf(eng)); break;
        case ID::BASS_SLIDE_TIME:
            // eng is ms (10..500, log).  Converted ONCE here through the same
            // slew law as glide.time, so a slide and a glide of equal ms match.
            L.bassSlideRate = glideRateFromMs(eng);
            break;
        case ID::BASS_ACCENT_AMP:
            // 0..1 -> gain x1..x2 (+6 dB max) on accented steps.
            L.bassAccentAmp = eng * kBassAccentAmpMax;
            break;
        case ID::BASS_ACCENT_FILTER:
            // 0..1 -> filter-env depth x1..x2 on accented steps (needs a
            // non-zero filter.env_amount to be heard).
            L.bassAccentEnv = eng * kBassAccentEnvMax;
            break;

        default:
            // Not yet handled (remaining FX/sequencer) or deliberately unwired
            // above: consumed silently by design — see header note.
            break;
    }
}

// -----------------------------------------------------------------------------
// Tempo-sync helpers (PHASE3_BPMCLOCK_SPEC.md §4/§6).  Control-plane only —
// called from applyParam on an actual dirty param, never per-block.
// -----------------------------------------------------------------------------

void SynthCore::applyLfoRate(LfoState& lfo)
{
    // freqForMode() returns <=0 for kFree ("not synced"); every other mode
    // returns the clock-derived Hz (corrected divide, see TempoClock.h).
    const float synced = _clock.freqForMode(lfo.syncMode);
    lfo.osc.setRateHz(synced > 0.0f ? synced : lfo.freeHz);
}

void SynthCore::applyDelayTime()
{
    // Deliberately the same shape as applyLfoRate above: freqForMode() returns
    // <=0 for kFree ("not synced") and the clock-derived Hz otherwise, so the
    // Free fallback is a single ternary rather than a mode branch.
    const float synced = _clock.freqForMode(_fxDelaySyncMode);

    // Hz -> ms is one reciprocal.  A division longer than the delay buffer is
    // possible — the line is 650 ms, so at 120 BPM 1/2 (1000 ms) and 1/4D
    // (750 ms) already exceed it, and slower tempi push more divisions over.
    // FxChain::setDelayTime clamps to kMaxDelayMs, so the delay stays audible
    // rather than silent, but it is NOT the selected division any more.  That
    // is a buffer limit, not a bug — raising it means raising kDelayLen and the
    // RAM budget together.  No factory program syncs the delay (all 63 are
    // Free), so this only bites a hand-set division.
    const float ms = (synced > 0.0f) ? (1000.0f / synced) : _fxDelayFreeMs;
    _fx.setDelayTime(ms);
}

// -----------------------------------------------------------------------------
// Bass sequencer events -> this layer's allocator.  Audio plane, same context
// as the arp's direct allocator calls (renderBlock, before voices render).
//
//   NoteOn            -> alloc.noteOn, with the layer's accent boosts if the
//                        step is accented (0,0 otherwise = plain note).
//   NoteOn + kSlide   -> the sequencer always emits it IMMEDIATELY followed by
//                        NoteOff(previous note).  The pair becomes ONE
//                        alloc.slideNote(prev -> new): a legato pitch move at
//                        bass.slide_time, no envelope restart, whatever the
//                        poly mode / legato switch.  The NoteOff is consumed.
//   NoteOff           -> alloc.noteOff.
//
// Accent on a SLID-INTO step: a slide does not re-strike, so there is no new
// note for the accent to boost — it is ignored there (flagged deviation).
// No LFO retrigger: sequenced notes behave like the arp's, not like keys.
// -----------------------------------------------------------------------------
void SynthCore::applyBassEvents(Layer& L)
{
    const int n = L.bass.eventCount();
    for (int i = 0; i < n; ++i) {
        const BassEvent& e = L.bass.event(i);
        if (e.type != BassEvent::NoteOn) {
            L.alloc.noteOff(e.note);
            continue;
        }
        const bool  accent = (e.flags & BassEvent::kAccent) != 0;
        const float aAmp   = accent ? L.bassAccentAmp : 0.0f;
        const float aEnv   = accent ? L.bassAccentEnv : 0.0f;

        const bool slidePair = (e.flags & BassEvent::kSlide) && (i + 1 < n)
                            && L.bass.event(i + 1).type == BassEvent::NoteOff;
        if (slidePair) {
            L.alloc.slideNote(L.bass.event(i + 1).note, e.note, e.velocity,
                              L.bassSlideRate, aAmp, aEnv);
            ++i;                                  // NoteOff consumed by the slide
        } else {
            L.alloc.noteOn(e.note, e.velocity, aAmp, aEnv);
        }
    }
}

void SynthCore::refreshSyncedRates()
{
    // T2: the delay first, so a BPM edit cannot leave it on the previous
    // tempo's time.  A Free delay harmlessly re-asserts _fxDelayFreeMs, the
    // same no-op the Free LFOs below rely on — no branch needed here either.
    applyDelayTime();

    // D-1: the step sequencer is the fifth consumer of the shared clock.  A
    // Free sequencer returns immediately (one compare), so a BPM sweep costs
    // nothing unless it is actually synced.  The arp needs no call here — it
    // re-validates its own cached duration against clock.bpm() in tick().
    _seq.updateFromClock(_clock);

    // Bass sequencers: event-driven like the seq (a Free one is a no-op), both
    // layers because the clock is shared.
    for (Layer& lz : _layers) lz.bass.updateFromClock(_clock);

    // All four, unconditionally: a Free LFO harmlessly re-asserts freeHz (a
    // no-op — same value it already has), so no branch on syncMode is needed
    // here.  Only reached on a clock edit (BPM/source), which is rare compared
    // to block rate.
    //
    // BOTH layers, because the clock is shared: a tempo change must re-resolve
    // every synced LFO in the instrument, not just the audible layer's — layer
    // B may become audible on the very next block.
    for (Layer& lz : _layers) {
        applyLfoRate(lz.lfo1);
        applyLfoRate(lz.lfo2);
    }
}

// -----------------------------------------------------------------------------
// Re-cut the voice pool between the layers.  Audio plane (applyParam context),
// which is what makes the hard-kill below safe: voices are only ever mutated
// from here and from drainNoteEvents, in the same context.
//
// POLICY (signed off): a split change hard-kills every voice, then rebinds.
// The alternatives — letting sounding voices finish, or killing only voices
// that fall outside their new slice — both leave a voice being rendered by one
// layer while another layer believes it owns it, which is how stuck notes and
// double-triggered envelopes happen.  A split change is a deliberate,
// non-real-time action; a clean break is the honest behaviour.
// -----------------------------------------------------------------------------
void SynthCore::repartitionVoices()
{
    using namespace Params;

    const int mode = _router.mode();

    // Single mode: layer A owns everything and voice_split is ignored — one
    // patch should never be limited to half the polyphony because of a setting
    // that is not in effect.
    uint8_t countA;
    if (mode == PerfRouter::kModeSingle) {
        countA = VoiceAllocator::kMaxVoices;
    } else {
        // The 'voice_split' option set is "1+7", "2+6", ... so option index + 1
        // is layer A's share and the remainder is layer B's.
        const size_t iSplit = ParameterStore::indexOf(ID::PERF_VOICE_SPLIT);
        const int    opt    = Curves::toOptionIndex(kParams[iSplit],
                                                    _store.getByIndex(iSplit));
        const int    a      = opt + 1;
        countA = static_cast<uint8_t>(
            (a < 1) ? 1 : (a > (int)VoiceAllocator::kMaxVoices - 1)
                              ? (int)VoiceAllocator::kMaxVoices - 1
                              : a);
    }

    if (countA == _splitCountA) return;      // cut unchanged: do nothing at all
    _splitCountA = countA;

    // Silence the WHOLE pool before either allocator is rebound.  Doing it per
    // layer would let the first rebind hand voices to A that B then silences.
    for (Voice& v : _voices) v.hardKill();
    for (Layer& lz : _layers) lz.arp.allNotesOff();
    for (Layer& lz : _layers) lz.bass.allNotesOff();

    _layers[0].setSlice(_voices, countA);
    _layers[1].setSlice(_voices + countA,
                        VoiceAllocator::kMaxVoices - countA);

    // Re-fan both layers' patch state onto their NEW slices (fault 3 / D-11).
    //
    // The ~80 parameter fan-outs in applyParam() write to L.voices(), i.e. the
    // slice a layer owned AT THE MOMENT THE KNOB MOVED — they only run on a
    // parameter change. A voice therefore keeps whatever patch was last fanned
    // into it. When repartition hands a voice from one layer to the other (any
    // A-growing voice_split: 5+3, 6+2, 7+1, and every Single<->Layer/Split mode
    // change), the acquiring layer's allocator will play that voice while its
    // DSP still holds the DONOR layer's cutoff, envelopes, bend range, arb
    // table and per-voice DC — so the note sounds like the wrong layer. That is
    // exactly the "5th key triggers layer B" report: voice 4, freshly given to
    // A, still carried B's patch.
    //
    // Rehydrating here — once, off the back of an operation that has already
    // hard-killed the pool, and which only happens on a mode/split knob move —
    // costs nothing in the audio path and closes the mode-change variants too,
    // not just voice_split. Perf/global params are deliberately skipped: they
    // are not per-layer patch state (this mirrors the save filter in
    // Patch.cpp — isPatchScope()).
    rehydrateLayer(0);
    rehydrateLayer(1);
}

// Push every patch-scoped parameter's CURRENT stored value back onto one
// layer's voices, reproducing what a patch load does for that layer. Called
// after repartitionVoices() moves the slice boundary (fault 3 / D-11). Control
// plane only (applyParam context); never per-block. A layer that owns zero
// voices (layer B in Single mode) still runs cheaply — every fan-out loop over
// an empty slice simply does not execute.
void SynthCore::rehydrateLayer(uint8_t layer)
{
    using namespace Params;
    for (size_t i = 0; i < kParamCount; ++i) {
        if (!isPatchScope(kParams[i].scope)) continue;   // perf/global: not per-layer
        applyParam(i, _store.getByIndex(i, layer), layer);
    }
}

// -----------------------------------------------------------------------------
// perf.balance -> the two bus gains.  "Full at centre", NOT an equal-power or
// linear pan law:
//
//     balance   0 ....... 64 ....... 127
//     layer A   1.0 ..... 1.0 ..... 0.0
//     layer B   0.0 ..... 1.0 ..... 1.0
//
// Centre therefore leaves BOTH layers at unity — which is what a layered patch
// should sound like out of the box, and is also the condition renderBlock
// tests to skip its mixing stage entirely.  A conventional pan law would put
// centre at ~0.7 on each side and quietly halve the level of every existing
// patch the moment Performance was switched on.
// -----------------------------------------------------------------------------
void SynthCore::layerGains(float balance, float& gA, float& gB)
{
    constexpr float kCentre = 64.0f;
    constexpr float kSpan   = 127.0f - kCentre;   // 63

    const float b = (balance < 0.0f) ? 0.0f : (balance > 127.0f) ? 127.0f : balance;

    gA = (b <= kCentre) ? 1.0f : 1.0f - (b - kCentre) / kSpan;
    gB = (b >= kCentre) ? 1.0f : b / kCentre;
}

void SynthCore::applyArbTable(int unit, uint8_t layer)
{
    Layer& L = _layers[layer & 1u];
    uint16_t len = 0;
    const int16_t* table =
        WavetableLib::akwfTable(L.arbBank[unit], L.arbIndex[unit], len);
    // Table swap is glitch-safe (block boundary, phase preserved) and a
    // nullptr legally selects OscCore's naive-saw fallback — see the
    // guards in WavetableLib and OscCore.
    for (Voice& v : L.voices())
        v.oscSection().setArbTable(unit, table, len);
}

// -----------------------------------------------------------------------------
// The block — audio plane entry point.
// -----------------------------------------------------------------------------

// preenFM3 port: parameter application extracted so the control plane can flush
// it BEFORE pushing a note. renderBlock drains notes first (upstream's order),
// which meant a note queued in the same block as a poly-mode change played with
// the old mode and was then killed by the change.
// preenFM3 port: the delay lines are int16 and attached separately.
void SynthCore::clearDelayLine()
{
    _fx.clearDelayLine();
    _snapSlews = true;
}

void SynthCore::attachJfbkLines(int16_t* pool)
{
    for (size_t v = 0; v < VoiceAllocator::kMaxVoices; ++v)
        for (int u = 0; u < 2; ++u)
            _voices[v].oscSection().attachJfbkStorage(
                u, pool + ((v * 2u) + (size_t)u) * JpFeedbackOsc::kLineSamples);
}

void SynthCore::attachDelayLines(int16_t* lines, uint32_t samplesPerLine)
{
    _fx.beginDelay(lines, samplesPerLine);
}

void SynthCore::drainParams()
{
    //
    //    The store hands back a SLOT, which carries both the parameter and its
    //    layer; the engine now consumes both.  Shared parameters (FX chain,
    //    sequencer) report layer 0 whichever layer wrote them, so they reach
    //    their singleton exactly once — never twice, never for the wrong one.
    //
    //    In Single mode layer B owns no voices, so its fan-out loops execute
    //    zero times: B's parameters cost the switch dispatch and nothing else,
    //    and they stay coherent for the moment the user switches to Layer.
    const float* snap = _store.acquireSnapshot();
    size_t slot;
    while ((slot = _store.takeNextDirty()) != ParameterStore::kInvalidIndex)
        routeParam(slot, snap[slot]);

    // Advance anything still gliding.  This is what turns a stepped knob into a
    // continuous one; see the SlewBank comment in the header for why it lives
    // at the drain rather than in the store or the DSP objects.
    tickSlewBank(snap);
}

void SynthCore::renderBlock(float* left, float* right, size_t n)
{
    // 1. Note events queued since the last block.
    drainNoteEvents();

    // 1b. External MIDI clock (Phase 9): apply any BPM / transport handed off by
    //     the platform's realtime-byte handlers.  No-op unless the clock source
    //     is External and a tempo/transport actually arrived → byte-identical
    //     for the internal-clock default.
    drainExternalClock();

    // 2. Changed parameters only (see drainParams()).
    drainParams();

    // preenFM3 port: a preset load lands on its values. Without this they ramp
    // from the old preset's, and the delay glides (and bends) after them.
    if (_snapSlews) {
        _snapSlews = false;
        const float* snap = _store.acquireSnapshot();
        for (uint8_t i = 0; i < _slew.nActive; ++i) {
            const uint16_t slot = _slew.active[i];
            _slew.cur[slot] = snap[slot];
            applyParam(Params::paramOfSlot(slot), snap[slot], Params::layerOfSlot(slot));
        }
        _slew.nActive = 0;
        _fx.snapDelayTime();
    }

    // 3. Clear the bus, then add every ACTIVE voice.  Idle voices cost one
    //    branch — the v1 all-voices-always-run drain is designed out.
    memset(left,  0, n * sizeof(float));
    memset(right, 0, n * sizeof(float));

    // 3a. Shared, once-per-block modulation sources.
    //
    //     The sequencer and the arpeggiator clock are SINGLETONS by design
    //     (signed off): one global sequencer, one global BPM clock.  They are
    //     therefore ticked ONCE, here, before either layer is rendered — a
    //     per-layer tick would advance the pattern twice as fast the moment a
    //     second layer became audible.
    _seq.tick(kBlockMs);
    const float seqVal = _seq.getOutput();      // ±depth, 0 when disabled/idle
    const float auxVal = _seq.getAuxOutput();

    // Aux lane (Stage B/C/D): a second block-rate output on the same clock,
    // routed to its own destination.  Emits 0 while dest==None/idle, so an
    // unused aux lane leaves every accumulator untouched → byte-identical.
    //
    // Pan and the two FX mods are BUS-level: they belong to the shared chain,
    // not to either layer, so they are resolved out here.  Stage D FX mods are
    // stateful on FxChain and must be written EVERY block — to auxVal when
    // targeted, to 0 otherwise — or a stale mod persists after a dest change.
    float panTarget       = 0.0f;
    float auxToneTiltMod  = 0.0f;
    float auxDriveMod     = 0.0f;
    float auxDelaySendMod = 0.0f;
    switch (_seq.auxDestination()) {
        case SeqAuxDest::Pan:       panTarget      += auxVal;  break;
        case SeqAuxDest::Tone:      auxToneTiltMod  = auxVal;  break;  // EQ tilt
        case SeqAuxDest::Drive:     auxDriveMod     = auxVal;  break;  // saturator input
        case SeqAuxDest::DelaySend: auxDelaySendMod = auxVal;  break;  // additive on mix
        case SeqAuxDest::Filter:                               break;  // per-layer, below
        case SeqAuxDest::None:
        default:                                               break;
    }
    _fx.setToneTiltMod(auxToneTiltMod);
    _fx.setDriveAmountMod(auxDriveMod);
    _fx.setDelayMixMod(auxDelaySendMod);

    // 3b. Bus routing for perf.balance.
    //
    //     THE INERT PATH IS THE POINT.  At centre balance both gains are
    //     exactly 1.0 and no ramp is in flight, so layer B is pointed at the
    //     caller's buffers too: both layers accumulate into one bus in pool
    //     order, exactly as the single-layer engine did, and the mixing stage
    //     below is skipped entirely.  The scratch buffers are reserved but
    //     never touched, and the render stays byte-identical.
    //
    //     Voices are contiguous and layer A owns the low slice, so rendering A
    //     then B preserves the pool-order float accumulation the baseline had.
    //     Changing that order would change the sum's rounding.
    float gainA = 1.0f, gainB = 1.0f;
    layerGains(_balance, gainA, gainB);

    // The VCA-mod half of the gain is only KNOWN inside the layer loop (it
    // needs the LFO tick), but the routing decision has to be made before it.
    // ampModActive() answers "could it move off unity?" from state alone, so
    // the choice is made on a cheap conservative predicate rather than by
    // ticking the LFOs early and having to remember not to tick them again.
    const bool ampCouldMove = _layers[0].ampModActive() ||
                              _layers[1].ampModActive() ||
                              _seq.destination() == SeqDest::Amp;

    const bool balanceInert = (gainA >= 1.0f && gainB >= 1.0f && !ampCouldMove &&
                               _layers[0].gainCur >= 1.0f &&
                               _layers[1].gainCur >= 1.0f);

    // Per-layer bus gain TARGETS: balance x that layer's VCA-mod factor.  The
    // two are multiplied into one number because they are applied at the same
    // point by the same ramp — a separate ramp each would cost a second pass
    // over the buffer for no audible benefit.
    float gainTarget[2] = { gainA, gainB };

    float* busL[2] = { left, balanceInert ? left  : _busBL };
    float* busR[2] = { right, balanceInert ? right : _busBR };
    if (!balanceInert) {
        memset(_busBL, 0, n * sizeof(float));
        memset(_busBR, 0, n * sizeof(float));
    }

    // 3c. Per layer: tick its LFOs, distribute its modulation, render it.
    for (size_t li = 0; li < 2; ++li) {
        Layer& lz = _layers[li];

        // A layer with no voices (layer B in Single mode) is skipped whole:
        // no LFO tick, no fan-out, no render.  "Do not calculate if not
        // required" — and it is what makes Single mode cost what it always did.
        if (lz.voiceCount() == 0) continue;

        // filter.cutoff smoothing.  Advanced BEFORE the voice work so this block
        // renders with the new value, and fanned out to EVERY voice of the
        // layer - including idle ones.  Pushing to idle voices is the point:
        // renderBlock skips them, so if they were not kept in step, a note
        // triggered mid-sweep would start on a stale cutoff while its siblings
        // sat on the current one.
        //
        // tickBlock() is the closed-form N-sample advance - one multiply, exact,
        // not an approximation of the per-sample recurrence.  At smooth_ms = 5
        // it covers ~44% of the remaining distance per block, spreading a detent
        // over roughly three blocks (~9 ms) instead of landing whole.  When
        // settled it is a single bool test, so a static filter costs nothing.
        // Phase 3 LFOs (spec §4/§5): tick each ENGAGED LFO (any destination
        // depth > 0) once, then distribute the net per-destination values to
        // every active voice of THIS layer.  A disengaged LFO is not ticked at
        // all — its phase stays frozen; since its depths are zero the sums are
        // zero regardless, which also gives the spec's "one final block of zero
        // destination values" on the engaged->disengaged transition for free.
        const float u1 = lz.lfo1.engaged() ? lz.lfo1.osc.tickBlock() : 0.0f;
        const float u2 = lz.lfo2.engaged() ? lz.lfo2.osc.tickBlock() : 0.0f;

        // G1/G2 lane split.  LFO1's pitch term travels its OWN lane so the
        // voice can steer it (with the pitch env) per mix.pitch_mod_dest;
        // LFO1's PWM term likewise, so the section can scale it per osc.  LFO2
        // and the sequencer stay in the common lanes — the JP-8000 never routed
        // them (manual p.112).
        //
        // pitchDepthTotal() == depthPitch when the mod wheel is at rest, so the
        // default patch is arithmetically unchanged (see LfoState).
        // LFO2 master gain (mod-wheel VCA).  Computed ONCE and folded into u2 so
        // every LFO2 destination is scaled identically for one extra multiply.
        // 1.0f (transparent) unless the wheel switch is armed — see LfoState.
        // Applied here, BEFORE the sequencer adds into the common lanes below,
        // so the wheel scales LFO2 only and never the sequencer.
        const float u2g = u2 * lz.lfo2.outputGain();

        // LFO1 → pitch follows the JP-8000 depth curve (sign-off 5b,
        // JpModLaw: full depth ±23.8 st).  LFO2 → pitch follows the SAME curve
        // since 2026-10-31: scene 19 measured the JE's LFO2 +32 at 13.6 st p-p
        // (curve: 14.3) where the old linear ±7 st gave half (6.6).  The
        // sequencer keeps the linear ±7 st.  The pre-5b LFO1 value is kept for
        // JtXmod's X-MOD routing only (one multiply).  Both curves are one
        // cubic per block — control rate, never per sample.
        const float lfo1Depth      = lz.lfo1.pitchDepthTotal();
        // JP fade (env_law = JpEnv): the JP ramps the depth CONTROL in and the
        // law shapes it, so the curve takes depth x fade gain (scene 18: the
        // accelerating fade-in).  JT: the linear delay gain scales the output.
        float pitchSemisLfo1       = lz.lfo1.osc.jpFade()
            ? lz.lfo1.osc.lastUnit() * JpModLaw::lfoPitchSemis(lfo1Depth * lz.lfo1.osc.delayGain())
            : u1 * JpModLaw::lfoPitchSemis(lfo1Depth);
        const float pitchLfo1Lin   = u1 * lfo1Depth * kLfoPitchMaxSemis;
        float pitchSemisCommon = u2g * JpModLaw::lfoPitchSemis(lz.lfo2.depthPitch);
        float filterCutInput   = u1 * lz.lfo1.depthFilter + u2g * lz.lfo2.depthFilter;
        // JP filter path: the same LFOs in OCTAVES through the JP depth curve
        // (FilterSection::setLfoCutoffJp).  Sequencer filter lanes are summed
        // separately below so the JP path can keep them on the octaveCtrl bus.
        const float filterLfoJpOct = (u1  * JpModLaw::depthCents(lz.lfo1.depthFilter)
                                    + u2g * JpModLaw::depthCents(lz.lfo2.depthFilter)) * (2.0f / 1200.0f);
        // x2 (2 x D, like the pitch envelope's reach): scene 19 v19 measured the
        // JT at exactly half the JE's sweep with 1 x D (7.8 vs 15.8 cutoff codes p-p).
        float filterSeqOnly = 0.0f;
        float pwmLfo1          = u1 * lz.lfo1.depthPwm;
        float pwmCommon        = u2g * lz.lfo2.depthPwm;

        // The shared sequencer feeds BOTH layers' lanes — one pattern
        // modulating the whole instrument is what "global sequencer" means.
        switch (_seq.destination()) {
            case SeqDest::Pitch:  pitchSemisCommon += seqVal * kLfoPitchMaxSemis; break;
            case SeqDest::Filter: filterCutInput   += seqVal; filterSeqOnly += seqVal; break;
            case SeqDest::Pwm:    pwmCommon        += seqVal;                     break;
            case SeqDest::Amp:                                                    break; // global stage
            case SeqDest::None:
            default:                                                              break;
        }
        if (_seq.auxDestination() == SeqAuxDest::Filter) { filterCutInput += auxVal; filterSeqOnly += auxVal; }

        // VCA mod, PER LAYER (v1 topology): base = v1 AMP_MOD_FIXED_LEVEL
        // (voice.amp_level, default 1.0) with the two LFO tremolo terms adding
        // on top (v1 ampModMixer slots 1/2), plus the shared sequencer when it
        // is routed to Amp.
        //
        // Applied to THIS LAYER'S BUS, which puts it BEFORE the FX chain and
        // reverb — where v1 had it, and the only place two layers can carry two
        // different tremolos.  The consequence is deliberate and worth knowing:
        // tremolo now modulates what is FED to the delay and reverb rather than
        // their output, so tails are no longer chopped by it.
        //
        // At the default patch this is exactly 1.0 + 0 + 0, so the gain stays
        // unity, the mixing stage stays inert, and the render is unchanged.
        //
        // Tremolo depth law (2026-10-31): the JP's LFO → amp knob sets a
        // modulation index of about depth² (JE: +32 -> 4.8 dB p-p, +48 ->
        // 10.9 dB; depth² gives 4.5 / 11.5 dB).  The old linear index made the
        // JT's tremolo ~2x deeper (scene 19: 41 dB vs 10.5 dB with filter).
        // One law for both LFOs, as on the JP.  Two extra multiplies per block.
        float ampMul = lz.ampFixedLevel + u1  * JpModLaw::ampIndex(lz.lfo1.depthAmp)
                                        + u2g * JpModLaw::ampIndex(lz.lfo2.depthAmp);
        if (_seq.destination() == SeqDest::Amp) ampMul += seqVal;
        // C3 (Kris 5 Nov): a VCA cannot go below zero.  With AMP LEVEL under
        // 1.0, a sequencer rest or the low half of a deep tremolo drove ampMul
        // negative, which played the layer PHASE-INVERTED instead of silent.
        // One compare per layer per block; unity patches never reach it.
        if (ampMul < 0.0f) ampMul = 0.0f;
        gainTarget[li] *= ampMul;

        // Arpeggiator (Phase 9): one block-rate tick, driving THIS layer's
        // allocator and reading the SHARED clock for its synced rate.  When
        // disabled it early-returns (releasing any lingering arp note), so a
        // disabled arp costs one bool test and leaves the allocator untouched.
        // Ticked in the same audio-plane context as drainNoteEvents, so its
        // noteOn/off run exactly where the note ring already mutates voices.
        lz.arp.tick(kBlockMs, lz.alloc, _clock);

        // Bass sequencer (bass-seq P2): one block-rate tick, then apply its
        // events to THIS layer's voices.  Disabled => tick is one bool test and
        // emits nothing, so the loop in applyBassEvents does not run.
        lz.bass.tick(kBlockMs);
        if (lz.bass.eventCount() > 0) applyBassEvents(lz);

        for (Voice& v : lz.voices()) {
            if (!v.isActive()) continue;
            v.setLfoPitchSemis(pitchSemisCommon);
            v.setRoutedLfoPitchSemis(pitchSemisLfo1);
            v.setRoutedLfoLinSemis(pitchLfo1Lin);
            v.filter().setLfoCutoff(filterCutInput);
            v.filter().setLfoCutoffJp(filterSeqOnly, filterLfoJpOct);
            v.oscSection().setLfoPwm(pwmLfo1, pwmCommon);
        }

        for (Voice& v : lz.voices())
            if (v.isActive()) v.render(busL[li], busR[li], n);
    }

    // 3d. Mix the layers with a per-sample gain ramp.  Skipped entirely on the
    //     inert path, where both layers already wrote the same bus.
    //
    //     Ramped rather than stepped for the same reason master volume is: a
    //     balance knob swept by hand delivers a staircase of block-rate values,
    //     and stepping a bus gain is an audible zipper.
    if (!balanceInert) {
        const float stepA = (gainTarget[0] - _layers[0].gainCur) / (float)n;
        const float stepB = (gainTarget[1] - _layers[1].gainCur) / (float)n;
        float cA = _layers[0].gainCur;
        float cB = _layers[1].gainCur;
        for (size_t i = 0; i < n; ++i) {
            left[i]  = left[i]  * cA + _busBL[i] * cB;
            right[i] = right[i] * cA + _busBR[i] * cB;
            cA += stepA;
            cB += stepB;
        }
        _layers[0].gainCur = gainTarget[0];
        _layers[1].gainCur = gainTarget[1];
    }

    // VCA-mod base = v1 AMP_MOD_FIXED_LEVEL (VOICE_AMP_LEVEL), default 1.0;
    // the LFO tremolo terms add on top (v1 ampModMixer slots 1/2).  At the
    // default patch this is exactly 1.0 + 0 = 1.0 → byte-identical output.
    //
    // STILL GLOBAL, and fed from layer A: this stage sits AFTER the FX chain
    // and reverb, so moving it per layer means moving it PRE-FX, which changes
    // where tremolo sits relative to the delay and reverb tails.  That is
    // audible for any patch with amp depth, so it is not done unasked.

    // 3a-bis. Per-patch FX chain (Phase 6, PHASE6_FXCHAIN_SPEC.md §3): the
    //     JP-8000 JPFX chain (saturation -> tone EQ -> mod -> delay -> limiter),
    //     an in-place stereo processor on the summed bus, AFTER the voice sum
    //     and BEFORE the global reverb (v1 order: FXChainBlock output feeds the
    //     GlobalFX reverb send).  Skipped entirely unless engaged (drive/mod/
    //     delay active), so the all-OFF default patch never touches it and the
    //     output stays byte-identical to pre-Phase-6 (Q6).  The chain mono-sums
    //     the bus (v1's single mono input), processes to stereo, and blends the
    //     wet result back against the dry bus via FX_DRY_MIX / FX_JPFX_MIX.
    // _fxEngaged is recomputed only when a stage SELECTOR moves, so it cannot
    // see the aux lane.  The tone tilt colours the bus whatever the drive mode
    // is, so it has to be able to engage the chain by itself — otherwise
    // choosing the aux Tone destination on an all-OFF chain did nothing at
    // all.  One bool OR per block; zero when the lane is idle.
    if (_fxEngaged || _fx.toneTiltActive())
        _fx.processBlock(left, right, n);

    // 3b. Global reverb (Phase 5, spec §3): a single post-mix stereo processor
    //     on the summed bus, BEFORE master volume so CC7 rides dry+wet together
    //     (v1 topology — reverb return is pre-fader).  Skipped entirely when
    //     bypassed (manual || mix<=1e-3), so the all-zero default patch never
    //     touches it and output stays byte-identical to pre-Phase-5.  The tank
    //     is 100% wet internally; processBlock does the dry+mix*wet blend.

    // 4. Master volume: one-pole toward target at block rate (~12 ms), then
    //    a per-sample ramp so even a hard CC7 jump is a short fade.
    //
    //    The Phase 3 amp LFO used to ride this same loop as a second global
    //    factor.  It no longer does: tremolo is per layer now and is applied on
    //    the layer bus, pre-FX (see the layer loop above).
    const float start = _masterCur;
    _masterCur += (_masterTarget - _masterCur) * 0.25f;
    const float masterStep = (_masterCur - start) / (float)n;

    // Global bus pan (Stage C): centre-normalised equal-power law, computed
    // ONCE per block (the only sinf/cosf here), then ramped per-sample in the
    // loop below.  Skipped entirely when centred AND already centred last block
    // (panTarget == 0, gains == 1) so the default patch pays nothing and stays
    // byte-identical.  Law: θ = (pan+1)·π/4 → cos/sin, ×√2 so centre = 1.0 both
    // channels (no −3 dB dip sweeping through centre); edges → √2 / 0.
    const bool panActive = (panTarget != 0.0f) || (_panLCur != 1.0f) || (_panRCur != 1.0f);
    float panLStart = _panLCur, panRStart = _panRCur, panLStep = 0.0f, panRStep = 0.0f;
    if (panActive) {
        const float p    = panTarget < -1.0f ? -1.0f : (panTarget > 1.0f ? 1.0f : panTarget);
        const float theta= (p + 1.0f) * 0.7853981634f;         // π/4
        constexpr float kSqrt2 = 1.4142135624f;
        const float tgtL = std::cos(theta) * kSqrt2;           // centre → 1.0
        const float tgtR = std::sin(theta) * kSqrt2;           // centre → 1.0
        panLStart = _panLCur; panRStart = _panRCur;
        _panLCur = tgtL; _panRCur = tgtR;
        panLStep = (_panLCur - panLStart) / (float)n;
        panRStep = (_panRCur - panRStart) / (float)n;
    }

    float g = start;
    if (panActive) {
        float pl = panLStart, pr = panRStart;
        for (size_t i = 0; i < n; ++i) {
            g  += masterStep;
            pl += panLStep;
            pr += panRStep;
            left[i]  *= g * pl;
            right[i] *= g * pr;
        }
    } else {
        for (size_t i = 0; i < n; ++i) {
            g += masterStep;
            left[i]  *= g;
            right[i] *= g;
        }
    }

    if (busy()) {
        _tailElapsed = 0;
        _flushing = false;
    } else if (_tailElapsed < 0x80000000u) {
        _tailElapsed += (uint32_t)n;
    }
}

} // namespace JT
