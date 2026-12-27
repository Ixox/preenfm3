// =============================================================================
// JpMap.cpp — JP-8000 / JP-8080 program -> JT-8000 parameter store
// =============================================================================
// See JpMap.h.  Ported step by step from the plugin importer
// (JT8000_Controller/Source/JP8000SyxImporter.cpp, loadPatch /
// loadPerformance, 27 Nov 2026).  The importer addressed parameters by v1 CC
// through JtBridge; here each CC is replaced by the ParamID it resolved to
// (JtBridgeTable.h), named, so the table reads the same and needs no bridge.
// The comments that justify each step are kept short: the full history
// (sign-offs, captures) stays with the importer's own comments.
//
// (c) 2026 Kris Bishop — MIT licensed.
// =============================================================================
#include "core/JpMap.h"

#include <math.h>
#include <string.h>

#include "core/AudioConfig.h"   // JT_COLD, JT_FLASH_DATA
#include "core/dsp/Curves.h"

namespace JT {
namespace JpMap {

using namespace Params;       // ParamDesc, Type, Scope, kParams
using namespace Params::ID;   // the ParamID constants (OSC1_WAVE, ...)

namespace {

// -----------------------------------------------------------------------------
// M-vance's tables (mv_perf.h, mv_prog_perf_ok, gen/mv_params.h)
// -----------------------------------------------------------------------------
} // namespace

const uint8_t kPerfMax[kPerfBytes] JT_FLASH_DATA = {
    2, 127, 127, 6, 16, 16, 3, 22, 22, 10, 10, 23, 23, 127, 127, 127 };

const uint8_t kPerfDefault[kPerfBytes] JT_FLASH_DATA = {
    kSingle, 60, 64, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

const uint8_t kInitPatch[kPatchBytes] JT_FLASH_DATA = {
    73, 78, 73, 84, 32, 80, 65, 84, 67, 72, 32, 32, 32, 32, 32, 32,
    0, 64, 0, 64, 0, 0, 0, 64, 0, 64, 64, 64, 0, 64, 0, 0,
    0, 0, 0, 25, 50, 0, 0, 2, 1, 127, 0, 64, 64, 64, 64, 0,
    64, 127, 64, 127, 64, 64, 0, 0, 127, 40, 0, 64, 64, 0, 0, 0,
    64, 0, 0, 2, 2, 0, 0, 0, 0, 2, 0, 127, 0, 127, 0, 127,
    0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127,
    0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127,
    0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127,
    0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127,
    0, 127, 0, 127, 0, 127, 0, 127, 0, 0, 127, 0, 0, 127, 0, 127,
    0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127,
    0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127,
    0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127,
    0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127,
    0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 127, 0, 0, 0, 0,
    0, 0, 0, 0, 10, 0, 0, 0,
};

namespace {

// -----------------------------------------------------------------------------
// Enum remaps — JP byte -> JT option INDEX (importer Delivery 2b tables)
// -----------------------------------------------------------------------------
// OSC1: 0 SuperSaw, 1 Tri-mod, 2 Noise, 3 Feedback, 4 Square, 5 Saw, 6 Tri
// preenFM3 port: Feedback is JFBK (21), not a saw, so X-MOD leaves it alone.
const uint8_t kOsc1WaveMap[] JT_FLASH_DATA = { 13, 20, 1, 21, 12, 18, 19 };
// OSC2: 0 Square, 1 Saw, 2 Triangle, 3 Noise
const uint8_t kOsc2WaveMap[] JT_FLASH_DATA = { 12, 18, 19, 1 };
// LFO1: 0 triangle, 1 saw, 2 pulse, 3 S&H  -> TRI, SAW, SQR, S&H
const uint8_t kLfo1WaveMap[] JT_FLASH_DATA = { 1, 2, 3, 4 };
// Filter type (0 HPF, 1 BPF, 2 LPF) x slope (0 -12, 1 -24) -> JP modes 17..22
const uint8_t kFilterVaTypeMap[3][2] JT_FLASH_DATA = {
    { 20, 19 }, { 22, 21 }, { 18, 17 } };
// Multi-FX: JP byte n -> JT fx.mod_effect 12 + n (N3, exact)
const uint8_t kMfxTypeMap[] JT_FLASH_DATA = {
    12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23 };
// Delay: 0 Pan L>R (confirmed), the rest FIXME placeholders (importer)
const uint8_t kDelayTypeMap[] JT_FLASH_DATA = { 3, 4, 5, 1, 2 };

// J6: JP part LFO1 SYNC (OFF, 1/16 .. 8M) -> JT lfo1.sync option index.
// The importer's JpLfoSync table (10 values snap to the nearest cycle
// length; the reasons are in JT8000_Controller/Source/JpLfoSync.cpp).
// JT options: 0 Free, 1 4Bars, 2 2Bars, 3 1Bar, 4 1/2, 5 1/4, 6 1/8,
// 7 1/16, 8 1/32, 9 1/4T, 10 1/8T, 11 1/16T, 12 1/4D, 13 1/8D, 14 1/16D.
const uint8_t kLfo1SyncMap[23] JT_FLASH_DATA = {
    0, 7, 10, 14, 6, 9, 13, 5, 12, 12, 4, 4, 3, 3, 3, 2, 2, 1, 1, 1, 1, 1, 1 };

// -----------------------------------------------------------------------------
// Transforms — how a JP byte becomes the importer's "CC value"
// -----------------------------------------------------------------------------
enum class Xform : uint8_t {
    Direct,          // raw byte
    Bool127,         // 0 -> 0, nonzero -> 127
    Signed64,        // bipolar, centre 64, passed through
    Signed64ToUni,   // |raw - 64| * 2  (the JP depth's sign is not kept)
    Signed64ToStep,  // raw - 64        (Int -64..+63 params)
    Osc1Wave, Osc2Wave, Lfo1Wave, MfxType, DelayType,
    Osc2Fine,        // JP 0..100 -> 0..127
    MonoMode,        // 0 -> Poly (0), nonzero -> Mono (1)
};

struct Slot { uint8_t offset; uint16_t id; Xform xf; };

// The importer's kSlots, offsets from the start of the patch (the name).
const Slot kSlots[] JT_FLASH_DATA = {
    { 0x10, LFO1_WAVEFORM,       Xform::Lfo1Wave },
    { 0x11, LFO1_FREQ,           Xform::Direct },
    { 0x12, LFO1_DELAY,          Xform::Direct },
    { 0x13, LFO2_FREQ,           Xform::Direct },
    { 0x17, MIX_BALANCE,         Xform::Signed64 },
    { 0x19, LFO1_PITCH_DEPTH,    Xform::Signed64ToUni },
    { 0x1A, LFO2_PITCH_DEPTH,    Xform::Signed64ToUni },
    { 0x1B, ENV_PITCH_DEPTH,     Xform::Signed64 },
    { 0x1C, ENV_PITCH_ATTACK,    Xform::Direct },
    { 0x1D, ENV_PITCH_DECAY,     Xform::Direct },
    { 0x1E, OSC1_WAVE,           Xform::Osc1Wave },
    { 0x21, OSC2_WAVE,           Xform::Osc2Wave },
    { 0x24, OSC2_FINE_TUNE,      Xform::Osc2Fine },
    { 0x29, FILTER_CUTOFF,       Xform::Direct },
    { 0x2A, FILTER_RESONANCE,    Xform::Direct },
    { 0x2B, FILTER_KEY_TRACK,    Xform::Signed64 },
    { 0x2C, LFO1_FILTER_DEPTH,   Xform::Signed64ToUni },
    { 0x2D, LFO2_FILTER_DEPTH,   Xform::Signed64ToUni },
    { 0x2E, FILTER_ENV_AMOUNT,   Xform::Signed64 },
    { 0x2F, ENV_FILTER_ATTACK,   Xform::Direct },
    { 0x30, ENV_FILTER_DECAY,    Xform::Direct },
    { 0x31, ENV_FILTER_SUSTAIN,  Xform::Direct },
    { 0x32, ENV_FILTER_RELEASE,  Xform::Direct },
    { 0x33, VOICE_AMP_LEVEL,     Xform::Direct },
    { 0x34, LFO1_AMP_DEPTH,      Xform::Signed64ToUni },
    { 0x35, LFO2_AMP_DEPTH,      Xform::Signed64ToUni },
    { 0x36, ENV_AMP_ATTACK,      Xform::Direct },
    { 0x37, ENV_AMP_DECAY,       Xform::Direct },
    { 0x38, ENV_AMP_SUSTAIN,     Xform::Direct },
    { 0x39, ENV_AMP_RELEASE,     Xform::Direct },
    { 0x3B, FX_BASS_GAIN,        Xform::Signed64ToStep },
    { 0x3C, FX_TREBLE_GAIN,      Xform::Signed64ToStep },
    { 0x3D, FX_MOD_EFFECT,       Xform::MfxType },
    { 0x3E, FX_MOD_MIX,          Xform::Direct },
    { 0x3F, FX_DELAY_EFFECT,     Xform::DelayType },
    { 0x41, FX_DELAY_FEEDBACK,   Xform::Direct },
    { 0x42, FX_DELAY_MIX,        Xform::Direct },
    { 0x45, GLIDE_ENABLE,        Xform::Bool127 },
    { 0x46, GLIDE_TIME,          Xform::Direct },
    { 0x47, VOICE_POLY_MODE,     Xform::MonoMode },
};

// The importer's kDefaults: JT-only values every JP import starts from (on
// top of the init reset).  CC 72 / 73 had no parameter and are dropped.
struct Def { uint16_t id; int16_t value; };
const Def kDefaults[] JT_FLASH_DATA = {
    { FILTER_ENGINE, 1 },              // VA Bank
    { FILTER_VA_TYPE, 17 },            // JP LPF-24 (always overwritten below)
    { FILTER_OBXA_MULTIMODE, 0 },
    { FILTER_OBXA_XPANDER_MODE, 0 },
    { FILTER_OBXA_RES_MOD_DEPTH, 0 },
    { FILTER_OCTAVE_CONTROL, 127 },    // full range (Kris 5 Nov)
    { FX_DRIVE, 0 },                   // the JP has no drive
    { FX_BASS_GAIN, 0 }, { FX_TREBLE_GAIN, 0 },   // flat (dump overwrites)
    { REVERB_BYPASS, 127 },
    { REVERB_SHIMMER, 64 }, { REVERB_FREEZE, 36 },
    { REVERB_LOWPASS, 0 },  { REVERB_HIPASS, 64 },
    { FX_DRY_MIX, 0 }, { FX_JPFX_MIX, 127 },      // J3c: all through JPFX
    { MIX_OSC1, 127 }, { MIX_OSC2, 127 },         // BALANCE crossfades them
    { MIX_NOISE, 0 }, { MIX_SUB, 0 },
    { VOICE_UNISON_DETUNE, 64 },
    { ENV_PITCH_SUSTAIN, 0 }, { ENV_PITCH_RELEASE, 0 },
    { LFO1_PWM_DEPTH, 0 }, { LFO2_PWM_DEPTH, 0 },
    { LFO2_DESTINATION, 0 },
    { SEQ_ENABLE, 0 },
};

int clamp(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// JP DELAY TIME byte -> ms of the full (long) delay: straight lines between
// points measured on JE-8086. The short types divide it.
struct TimePoint { uint8_t byte; uint16_t ms; };
const TimePoint kJpDelayTime[] JT_FLASH_DATA = {
    { 0, 0 },     { 40, 80 },   { 80, 280 },  { 90, 360 },  { 100, 460 },
    { 108, 540 }, { 115, 680 }, { 120, 900 }, { 127, 1250 },
};

float jpDelayDivisor(int jpType)
{
    return jpType == 2 ? 4.0f : jpType == 3 ? 8.0f : 1.0f;    // Pan / Mono Short
}

float jpDelayMs(int byte)
{
    int i = 1;
    while (i < 8 && byte > kJpDelayTime[i].byte) ++i;
    const TimePoint a = kJpDelayTime[i - 1], b = kJpDelayTime[i];
    return a.ms + static_cast<float>(byte - a.byte) * (b.ms - a.ms) / (b.byte - a.byte);
}

int jpDelayByte(float ms)
{
    int i = 1;
    while (i < 8 && ms > kJpDelayTime[i].ms) ++i;
    const TimePoint a = kJpDelayTime[i - 1], b = kJpDelayTime[i];
    return static_cast<int>(a.byte + (ms - a.ms) * (b.byte - a.byte) / (b.ms - a.ms) + 0.5f);
}

// juce::roundToInt, which the importer used: round to nearest, a tie to the
// EVEN integer (the FPU's default mode).  0.5 -> 0, 1.5 -> 2, -0.5 -> 0.
int roundToInt(float x)
{
    const float f = floorf(x);
    const float frac = x - f;
    const int i = static_cast<int>(f);
    if (frac > 0.5f) return i + 1;
    if (frac < 0.5f) return i;
    return (i % 2 == 0) ? i : i + 1;
}

int applyTransform(Xform xf, uint8_t raw)
{
    switch (xf) {
        case Xform::Direct:         return raw;
        case Xform::Bool127:        return raw != 0 ? 127 : 0;
        case Xform::Signed64:       return raw;
        case Xform::Signed64ToUni:  return clamp((raw > 64 ? raw - 64 : 64 - raw) * 2, 0, 127);
        case Xform::Signed64ToStep: return static_cast<int>(raw) - 64;
        case Xform::Osc1Wave:       return raw < 7  ? kOsc1WaveMap[raw]  : 1;
        case Xform::Osc2Wave:       return raw < 4  ? kOsc2WaveMap[raw]  : 1;
        case Xform::Lfo1Wave:       return raw < 4  ? kLfo1WaveMap[raw]  : 1;
        case Xform::MfxType:        return raw < 12 ? kMfxTypeMap[raw]   : 11;
        case Xform::DelayType:      return raw < 5  ? kDelayTypeMap[raw] : 3;
        case Xform::Osc2Fine:       return clamp((static_cast<int>(raw) * 127 + 50) / 100, 0, 127);
        case Xform::MonoMode:       return raw == 0 ? 0 : 1;   // option index
    }
    return raw;
}

// The importer's setParamByCC, by ParamID: 'value' is a 7-bit byte for a
// Continuous parameter, an option index for a Select, an integer for an Int,
// and >= 64 = on for a Toggle.  An unknown id is skipped (as the importer).
JT_COLD void setWire(ParameterStore& s, uint16_t id, int value, uint8_t layer,
                     Origin origin)
{
    const size_t idx = ParameterStore::indexOf(id);
    if (idx >= Params::kParamCount) return;
    const ParamDesc& d = Params::kParams[idx];
    switch (d.type) {
        case Type::Select: {
            const int maxIdx = d.optionCount > 0 ? d.optionCount - 1 : 0;
            s.setEngineering(id, static_cast<float>(clamp(value, 0, maxIdx)), origin, layer);
            break;
        }
        case Type::Toggle:
            s.setEngineering(id, value >= 64 ? 1.0f : 0.0f, origin, layer);
            break;
        case Type::Int:
            s.setEngineering(id, static_cast<float>(value), origin, layer);
            break;
        case Type::Continuous:
        default:
            s.set(id, static_cast<float>(clamp(value, 0, 127)) / 127.0f, origin, layer);
            break;
    }
}

// The importer's setEng: an engineering value (option index for a Select).
JT_COLD void setEng(ParameterStore& s, uint16_t id, float value, uint8_t layer,
                    Origin origin)
{
    s.setEngineering(id, value, origin, layer);
}

// Waveform-dependent Ctrl routing (importer osc1Ctrl1CC & co): 0 = none.
uint16_t osc1Ctrl1(uint8_t wave, bool& has)
{
    has = true;
    switch (wave) {
        case 0: return OSC1_SUPERSAW_DETUNE;           // SuperSaw: detune
        case 1: case 4: case 5: case 6: return OSC1_SHAPE_DC;
        default: has = false; return 0;                // Noise / Feedback
    }
}

JT_COLD void resetScope(ParameterStore& s, bool patch, bool shared,
                        uint8_t layer, Origin origin)
{
    for (size_t i = 0; i < Params::kParamCount; ++i) {
        const ParamDesc& d = Params::kParams[i];
        const bool isPatch  = d.scope == Scope::Patch;
        const bool isShared = d.scope == Scope::PatchShared;
        if ((patch && isPatch) || (shared && isShared))
            s.setEngineering(d.id, d.def, origin, layer);
    }
}

} // namespace

// =============================================================================
// Public
// =============================================================================

JT_COLD void initProgram(Program& p)
{
    memcpy(p.upper, kInitPatch, kPatchBytes);
    memcpy(p.lower, kInitPatch, kPatchBytes);
    memcpy(p.perf, kPerfDefault, kPerfBytes);
}

JT_COLD void sanitise(Program& p)
{
    for (size_t i = 0; i < kPatchBytes; ++i) {
        p.upper[i] &= 0x7Fu;
        p.lower[i] &= 0x7Fu;
    }
    for (size_t i = 0; i < kNameLen; ++i) {
        if (p.upper[i] < 32u || p.upper[i] > 125u) p.upper[i] = 32u;
        if (p.lower[i] < 32u || p.lower[i] > 125u) p.lower[i] = 32u;
    }
    for (size_t i = 0; i < kPerfBytes; ++i)
        if (p.perf[i] > kPerfMax[i]) p.perf[i] = kPerfDefault[i];
}

JT_COLD void programName(const Program& p, char out[kNameLen + 1])
{
    size_t n = kNameLen;
    for (size_t i = 0; i < kNameLen; ++i) {
        const uint8_t c = p.upper[i];
        out[i] = (c < 32u || c > 125u) ? ' ' : static_cast<char>(c);
    }
    while (n > 0 && out[n - 1] == ' ') --n;
    out[n] = '\0';
}

JT_COLD void resetLayer(ParameterStore& s, uint8_t layer, Origin origin)
{
    resetScope(s, true, false, layer, origin);
}

JT_COLD void resetShared(ParameterStore& s, Origin origin)
{
    resetScope(s, false, true, 0, origin);
}

JT_COLD int lfo1SyncIndex(int jpValue)
{
    return (jpValue >= 0 && jpValue < 23) ? kLfo1SyncMap[jpValue] : 0;
}

JT_COLD void applyPatch(ParameterStore& s, const uint8_t* jp, uint8_t layer,
                        Origin origin)
{
    auto d = [jp](size_t off) -> uint8_t {
        return off < kPatchBytes ? static_cast<uint8_t>(jp[off] & 0x7Fu) : 0u;
    };

    // Step 0: this layer's Patch scope back to init.
    resetLayer(s, layer, origin);

    // Step 1: JT-only values every import starts from.
    for (const Def& def : kDefaults) setWire(s, def.id, def.value, layer, origin);

    const uint8_t osc1Wave = d(0x1E);
    const uint8_t osc2Wave = d(0x21);
    const uint8_t mfxType  = d(0x3D);

    // Step 2: the slot table.
    for (const Slot& sl : kSlots)
        setWire(s, sl.id, applyTransform(sl.xf, d(sl.offset)), layer, origin);

    // Step 3: X-MOD depth (0x16) and OSC2 sync (0x22); the measured JP X-MOD
    // law (mix.xmod_type = JpXmod, index 1).
    setWire(s, MIX_CROSS_MOD, d(0x16), layer, origin);
    setWire(s, MIX_OSC_SYNC, d(0x22) != 0 ? 127 : 0, layer, origin);
    setEng(s, MIX_XMOD_TYPE, 1.0f, layer, origin);

    // Ring (0x15): baked at load, OSC2 muted and its balance gain on the ring.
    if (d(0x15) != 0) {
        const float bal   = static_cast<float>(clamp(d(0x17), 0, 127)) / 127.0f * 2.0f - 1.0f;
        const float balG2 = (bal < 0.0f) ? (1.0f + bal) : 1.0f;
        setWire(s, MIX_OSC2, 0, layer, origin);
        setWire(s, OSC2_RING_MIX, roundToInt(balG2 * 127.0f), layer, origin);
    }

    // Filter type x slope -> the JP modes.
    {
        const uint8_t t = d(0x27), sl = d(0x28);
        setWire(s, FILTER_VA_TYPE, (t < 3 && sl < 2) ? kFilterVaTypeMap[t][sl] : 17,
                layer, origin);
    }

    // J3d: OSC SHIFT (0x49, +/-2 oct) and OSC2 RANGE (0x23).
    // preenFM3 port, measured on JE-8086: the range is 1 semitone per step
    // (1..49 = -24..+24).  At 0 (-WIDE) and 50 (+WIDE) the fine knob sets the
    // interval instead, in half semitones around -/+24, up to 48.  Octaves go
    // to the lattice, the rest to OSC2 DETUNE (+/-12) then FREQ DC (+/-24).
    {
        const int shiftSemis = (clamp(d(0x49), 0, 4) - 2) * 12;
        const int range = clamp(d(0x23), 0, 50);
        const int fine  = clamp(d(0x24), 0, 100);
        const bool wide = (range == 0 || range == 50);
        float rangeSemis = static_cast<float>(range - 25);
        if (range == 50) rangeSemis = static_cast<float>(clamp(fine - 2,  0, 96)) * 0.5f;
        if (range == 0)  rangeSemis = static_cast<float>(clamp(fine - 98, -96, 0)) * 0.5f;
        auto latticeIdx = [](int semis) {
            return clamp(roundToInt(static_cast<float>(semis) / 12.0f) + 2, 0, 4);
        };
        setWire(s, OSC1_PITCH_OFFSET, latticeIdx(shiftSemis), layer, origin);
        const float total = static_cast<float>(shiftSemis) + rangeSemis;
        const int   oct2  = latticeIdx(roundToInt(total));
        const float rest  = total - static_cast<float>((oct2 - 2) * 12);
        const float det   = rest < -12.0f ? -12.0f : (rest > 12.0f ? 12.0f : rest);
        setWire(s, OSC2_PITCH_OFFSET, oct2, layer, origin);
        setEng(s, OSC2_DETUNE, det / 12.0f, layer, origin);
        setEng(s, OSC2_FREQ_DC, (rest - det) / 24.0f, layer, origin);
        if (wide) setEng(s, OSC2_FINE_TUNE, 0.0f, layer, origin);
    }

    // Ctrl1 / Ctrl2 by wave.
    {
        bool has = false;
        const uint16_t c1 = osc1Ctrl1(osc1Wave, has);
        if (has) setWire(s, c1, d(0x1F), layer, origin);
        if (osc1Wave == 0) setWire(s, OSC1_SUPERSAW_MIX, d(0x20), layer, origin);
        if (osc2Wave <= 2) setWire(s, OSC2_SHAPE_DC, d(0x25), layer, origin);
    }

    // SQUARE pulse width: shape_dc = 0.944 * byte / 127 (engineering).
    {
        constexpr float kJpPwSpan = 0.944f;
        if (osc1Wave == 4)
            setEng(s, OSC1_SHAPE_DC, kJpPwSpan * static_cast<float>(d(0x1F)) / 127.0f, layer, origin);
        if (osc2Wave == 0)
            setEng(s, OSC2_SHAPE_DC, kJpPwSpan * static_cast<float>(d(0x25)) / 127.0f, layer, origin);
    }

    // Step 3b: JP OSC1 Noise / Feedback, OSC2 Noise.
    if (osc1Wave == 2) {
        setWire(s, MIX_NOISE, 127, layer, origin);
        setWire(s, MIX_OSC1, 0, layer, origin);
    } else if (osc1Wave == 3) {
        // preenFM3 port: Harmonics and Feedback of JFBK, not the 5 ms comb.
        setWire(s, OSC1_SHAPE_DC, d(0x1F), layer, origin);
        setWire(s, OSC1_JFBK_FEEDBACK, d(0x20), layer, origin);
    }
    if (osc2Wave == 3) {
        setWire(s, MIX_NOISE, 127, layer, origin);
        setWire(s, MIX_OSC2, 0, layer, origin);
    }

    // M14: LFO2 wave is not in the JP patch: triangle.
    setWire(s, LFO2_WAVEFORM, 1, layer, origin);

    // Step 3d: bend ranges, legato, the JP envelope law.
    setEng(s, VOICE_BEND_RANGE,      static_cast<float>(clamp(d(0x43), 0, 24)), layer, origin);
    setEng(s, VOICE_BEND_RANGE_DOWN, static_cast<float>(clamp(d(0x44), 0, 24)), layer, origin);
    setEng(s, VOICE_LEGATO,          d(0x48) ? 1.0f : 0.0f, layer, origin);
    setEng(s, VOICE_ENV_LAW,         1.0f, layer, origin);

    // Step 3c: SQR PWM depth (Ctrl2) -> per-osc LFO1->PW scale.
    {
        const bool osc1Sqr = (osc1Wave == 4);
        const bool osc2Sqr = (osc2Wave == 0);
        if (osc1Sqr || osc2Sqr) {
            setWire(s, LFO1_PWM_DEPTH, 127, layer, origin);
            setEng(s, OSC1_PWM_LFO1_DEPTH,
                   osc1Sqr ? static_cast<float>(d(0x20)) / 127.0f : 0.0f, layer, origin);
            setEng(s, OSC2_PWM_LFO1_DEPTH,
                   osc2Sqr ? static_cast<float>(d(0x26)) / 127.0f : 0.0f, layer, origin);
        }
    }

    // The measured JP laws: PWM (JpPwm), LFO rates (JpRate).
    setEng(s, MIX_PWM_LAW,   1.0f, layer, origin);
    setEng(s, LFO1_RATE_LAW, 1.0f, layer, origin);
    setEng(s, LFO2_RATE_LAW, 1.0f, layer, origin);

    // M19: LFO1 & ENV destination (0x18) -> mix.pitch_mod_dest.
    setEng(s, MIX_PITCH_MOD_DEST, static_cast<float>(clamp(d(0x18), 0, 2)), layer, origin);

    // Step 4: JP-8080 DISTORTION (MFX byte 12): drive full, mod FX off.
    if (mfxType == 12) {
        setWire(s, FX_DRIVE, 127, layer, origin);
        setWire(s, FX_MOD_EFFECT, 0, layer, origin);
    }

    // Step 5: mod rate 0, LFO2 follows the mod wheel, the JP delay time.
    setWire(s, FX_MOD_RATE, 0, layer, origin);
    setEng(s, LFO2_MOD_WHEEL, 1.0f, layer, origin);
    {
        float ms = jpDelayMs(d(0x40)) / jpDelayDivisor(d(0x3F));
        if (ms < 10.0f) ms = 10.0f;
        setEng(s, FX_DELAY_TIME, ms, layer, origin);
    }
}

JT_COLD Performance::Setup applyProgram(ParameterStore& s, const Program& prog,
                                        uint8_t channelA, Origin origin)
{
    Program p = prog;
    sanitise(p);

    const uint8_t mode   = p.perf[kPfMode];
    const bool    single = (mode == kSingle);
    const uint8_t upperLayer = single ? 0u : 1u;
    const uint8_t lowerLayer = single ? 1u : 0u;

    s.beginBulk();
    // Pass 1: LOWER (Patch scope only), its LFO1 SYNC.
    resetShared(s, origin);
    applyPatch(s, p.lower, lowerLayer, origin);
    setEng(s, LFO1_SYNC, static_cast<float>(lfo1SyncIndex(p.perf[kPfLfo1SyncLower])),
           lowerLayer, origin);
    // Pass 2: UPPER last, the shared FX are UPPER's.
    resetShared(s, origin);
    applyPatch(s, p.upper, upperLayer, origin);
    setEng(s, LFO1_SYNC, static_cast<float>(lfo1SyncIndex(p.perf[kPfLfo1SyncUpper])),
           upperLayer, origin);
    s.endBulk();

    // The setup.  The importer forced 4+4 and channel B = A (a .syx has no
    // such bytes); M-vance's program carries them, and their defaults (3, 0,
    // 0) give exactly the importer's result.
    if (channelA < 1u || channelA > 16u) channelA = 1u;
    const uint8_t chA = single ? p.perf[kPfChUpper] : p.perf[kPfChLower];
    const uint8_t chB = single ? p.perf[kPfChLower] : p.perf[kPfChUpper];

    Performance::Setup su;
    su.perfMode     = mode;
    su.splitNote    = p.perf[kPfSplit];
    su.balance      = p.perf[kPfBalance];
    su.voiceSplit   = p.perf[kPfVoiceSplit];
    su.midiChannelA = chA ? chA : channelA;
    su.midiChannelB = chB ? chB : su.midiChannelA;
    return su;
}

// =============================================================================
// JT -> JP export (Phase 1b)
// =============================================================================
// The inverse of applyPatch, step by step.  Where the import is a plain law
// (a byte as byte/127, an index map, a ms scale) the export is its exact
// inverse, so a program that came from a JP patch exports back to the same
// bytes for those parameters.  Where the import throws information away, or
// the JT holds something the JP cannot say, the export picks the nearest and
// the loss is named here:
//   * LFO / ENV depths imported through |byte - 64| * 2 lose their sign: they
//     export as positive (64 + depth / 2).
//   * A JT wave with no JP wave goes to the nearest JP shape (table below);
//     JT-only filters to the nearest JP type and slope; the v1 MFX presets
//     to the nearest JP type; a delay OFF exports as type 0 with MIX 0.
//   * OSC2 RANGE exports in octaves (the JT pitch-offset lattice): semitone
//     ranges were already rounded to an octave on import.
//   * TONE, MULTI-FX and DELAY are one set on the JT (PatchShared, UPPER's on
//     import): both exported parts carry it, so a LOWER's own FX bytes are
//     not kept.  A delay time at the 10 ms floor exports as 0.
//   * Ctrl bytes the import ignores (Ctrl2 of a saw / triangle, Ctrl1 of a
//     noise oscillator) and the JP bytes the JT has no parameter for (e.g.
//     0x14, 0x3A) export as kInitPatch's.
//   * Every JT-only parameter (reverb, sequencer, arp, extra filters,
//     envelopes' curves ...) has no JP byte and is simply not exported: the
//     JT area 71 is where those live.
// Bytes the JT has no value for (the JP's unused / reserved bytes) stay at
// kInitPatch's.
namespace {

// 7-bit byte of a parameter's normalised value (exact inverse of byte / 127).
uint8_t byte7(const ParameterStore& s, uint16_t id, uint8_t layer)
{
    return Curves::normTo7bit(s.get(id, layer));
}

// Option index of a Select (or the integer of an Int / Toggle).
int index(const ParameterStore& s, uint16_t id, uint8_t layer)
{
    const float v = s.getEngineering(id, layer);
    return static_cast<int>(v < 0.0f ? v - 0.5f : v + 0.5f);
}

// JT osc wave (kOpt_osc_wave) -> nearest JP OSC1 wave
// (0 SuperSaw, 1 Tri-mod, 2 Noise, 3 Feedback, 4 Square, 5 Saw, 6 Triangle).
const uint8_t kJtToJpOsc1[22] JT_FLASH_DATA = {
    6,  // SIN    -> Triangle (the JP has no sine)
    5,  // SAW
    4,  // SQR
    6,  // TRI
    5,  // ARB    -> Saw
    4,  // PLS
    5,  // rSAW   -> Saw
    2,  // S&H    -> Noise
    6,  // vTRI
    5,  // BLS
    5,  // rBLS
    4,  // BLSQ
    4,  // BLP    (import target of Square)
    0,  // SSAW   (import target of SuperSaw)
    5,  // vSAW
    5,  // BLvSAW
    6,  // vTRI
    1,  // BLvTRI -> Tri-mod (its import target before JTRIM)
    5,  // JvSAW  (import target of Saw)
    6,  // JvTRI  (import target of Triangle)
    1,  // JTRIM  (import target of Tri-mod)
    3,  // JFBK   -> Feedback
};
// JT osc wave -> nearest JP OSC2 wave (0 Square, 1 Saw, 2 Triangle, 3 Noise).
const uint8_t kJtToJpOsc2[22] JT_FLASH_DATA = {
    2, 1, 0, 2, 1, 0, 1, 3, 2, 1, 1, 0, 0, 1, 1, 1, 2, 2, 1, 2, 2, 1 };
// JT lfo1.waveform (SIN TRI SAW SQR S&H NOISE) -> JP (0 tri, 1 saw, 2 pulse, 3 S&H).
const uint8_t kJtToJpLfo1[6] JT_FLASH_DATA = { 0, 0, 1, 2, 3, 3 };
// JT fx.mod_effect -> JP MFX type.  12..23 are the JP's own (exact); OFF and
// the v1 presets go to the nearest JP type.
const uint8_t kJtToJpMfx[24] JT_FLASH_DATA = {
    0,             // OFF (exported with MFX LEVEL 0)
    0, 1, 2,       // Chorus 1-3    -> Super Chorus SLW / MID / FST
    4, 5, 6,       // Flanger 1-3   -> Flanger Slow / Deep / Fast
    7, 8, 7, 8,    // Phaser 1-4    -> Deep Phasing / Jet Phasing
    3,             // Super Chorus  -> Super Chorus CLR
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
// JT fx.delay_effect (OFF, Mono Short, Mono Long, Pan L>R, Pan R>L, Pan Stereo)
// -> JP delay type (inverse of kDelayTypeMap).
const uint8_t kJtToJpDelay[6] JT_FLASH_DATA = { 0, 3, 4, 0, 1, 2 };
// JT filter.va_type -> JP {type (0 HPF, 1 BPF, 2 LPF), slope (0 -12, 1 -24)}.
const uint8_t kJtToJpFilter[23][2] JT_FLASH_DATA = {
    {2, 0}, {0, 0}, {1, 0}, {2, 1}, {2, 1},          // SVF LP2 HP2 BP2 NOTCH AP
    {2, 1}, {2, 0}, {1, 0}, {2, 1},                  // Moog LP4 LP2 BP2, Diode LP4
    {2, 0}, {0, 0}, {2, 0}, {0, 0},                  // Korg35 LP HP, TPT1 LP HP
    {2, 1}, {2, 0}, {0, 1}, {1, 0},                  // MoogDV LP4 LP2 HP4 BP
    {2, 1}, {2, 0}, {0, 1}, {0, 0}, {1, 1}, {1, 0},  // JP modes (exact)
};
// JT lfo1.sync option -> JP part LFO1 SYNC value.
const uint8_t kJtToJpSync[15] JT_FLASH_DATA = {
    0,   // Free
    18,  // 4 Bars  -> 4M
    16,  // 2 Bars  -> 2/1
    13,  // 1 Bar   -> 1/1
    10,  // 1/2
    7,   // 1/4
    4,   // 1/8
    1,   // 1/16
    1,   // 1/32    -> 1/16 (the JP has none shorter)
    5,   // 1/4T
    2,   // 1/8T
    1,   // 1/16T   -> 1/16 (nearest)
    9,   // 1/4D
    6,   // 1/8D
    3,   // 1/16D
};

uint8_t clamp7u(int v) { return static_cast<uint8_t>(clamp(v, 0, 127)); }

} // namespace

JT_COLD int lfo1SyncToJp(int jtIndex)
{
    return (jtIndex >= 0 && jtIndex < 15) ? kJtToJpSync[jtIndex] : 0;
}

JT_COLD void exportPatch(const ParameterStore& s, uint8_t layer, const char* name,
                         uint8_t out[kPatchBytes])
{
    memcpy(out, kInitPatch, kPatchBytes);
    if (name != nullptr) {
        size_t i = 0;
        for (; i < kNameLen && name[i] != '\0'; ++i) {
            const char c = name[i];
            out[i] = (c < 32 || c > 125) ? 32u : static_cast<uint8_t>(c);
        }
        for (; i < kNameLen; ++i) out[i] = 32u;
    }
    const uint8_t L = layer;

    // --- oscillators: the wave, then what the import's special cases leave
    const int  w1 = clamp(index(s, OSC1_WAVE, L), 0, 21);
    const int  w2 = clamp(index(s, OSC2_WAVE, L), 0, 21);
    const bool noiseFull = byte7(s, MIX_NOISE, L) == 127;
    const bool ringOn    = byte7(s, OSC2_RING_MIX, L) > 0 && byte7(s, MIX_OSC2, L) == 0;
    uint8_t jp1 = kJtToJpOsc1[w1];
    uint8_t jp2 = kJtToJpOsc2[w2];
    if (w1 == 1 && noiseFull && byte7(s, MIX_OSC1, L) == 0) jp1 = 2;          // M9 Noise
    else if (w1 == 1 && byte7(s, OSC1_FEEDBACK_AMOUNT, L) > 0) jp1 = 3;      // M10 Feedback
    if (w2 == 1 && noiseFull && byte7(s, MIX_OSC2, L) == 0 && ! ringOn) jp2 = 3;   // J3 Noise
    out[0x1E] = jp1;
    out[0x21] = jp2;

    // Ctrl1 / Ctrl2 by JP wave (inverse of the import's routing)
    constexpr float kJpPwSpan = 0.944f;
    auto pw = [&](uint16_t id) {   // SQR pulse width: shape_dc = 0.944 * byte / 127
        return clamp7u(roundToInt(s.getEngineering(id, L) / kJpPwSpan * 127.0f));
    };
    const bool pwmOn = byte7(s, LFO1_PWM_DEPTH, L) > 0;
    switch (jp1) {
        case 0: out[0x1F] = byte7(s, OSC1_SUPERSAW_DETUNE, L);
                out[0x20] = byte7(s, OSC1_SUPERSAW_MIX, L); break;
        case 3: if (w1 == 21) {                                          // JFBK
                    out[0x1F] = byte7(s, OSC1_SHAPE_DC, L);
                    out[0x20] = byte7(s, OSC1_JFBK_FEEDBACK, L);
                } else {
                    out[0x1F] = byte7(s, OSC1_FEEDBACK_AMOUNT, L);
                }
                break;
        case 4: out[0x1F] = pw(OSC1_SHAPE_DC);
                out[0x20] = pwmOn ? clamp7u(roundToInt(s.getEngineering(OSC1_PWM_LFO1_DEPTH, L) * 127.0f)) : 0;
                break;
        case 1: case 5: case 6: out[0x1F] = byte7(s, OSC1_SHAPE_DC, L); break;
        default: break;                                             // Noise
    }
    switch (jp2) {
        case 0: out[0x25] = pw(OSC2_SHAPE_DC);
                out[0x26] = pwmOn ? clamp7u(roundToInt(s.getEngineering(OSC2_PWM_LFO1_DEPTH, L) * 127.0f)) : 0;
                break;
        case 1: case 2: out[0x25] = byte7(s, OSC2_SHAPE_DC, L); break;
        default: break;
    }

    // X-MOD, sync, ring, balance, the pitch-mod destination
    out[0x16] = byte7(s, MIX_CROSS_MOD, L);
    out[0x22] = s.getEngineering(MIX_OSC_SYNC, L) >= 0.5f ? 1u : 0u;
    out[0x15] = ringOn ? 1u : 0u;
    out[0x17] = byte7(s, MIX_BALANCE, L);
    out[0x18] = static_cast<uint8_t>(clamp(index(s, MIX_PITCH_MOD_DEST, L), 0, 2));

    // OSC SHIFT / OSC2 RANGE from the octave lattice (shift = OSC1's offset)
    {
        const int i1 = clamp(index(s, OSC1_PITCH_OFFSET, L), 0, 4);
        const int i2 = clamp(index(s, OSC2_PITCH_OFFSET, L), 0, 4);
        out[0x49] = static_cast<uint8_t>(i1);
    }
    // OSC2 FINE: the import scaled 0..100 to 0..127
    out[0x24] = static_cast<uint8_t>(clamp(roundToInt(static_cast<float>(byte7(s, OSC2_FINE_TUNE, L)) * 100.0f / 127.0f), 0, 100));
    // preenFM3 port: OSC2 RANGE, the inverse of the import (half semitones).
    {
        const int i1 = clamp(index(s, OSC1_PITCH_OFFSET, L), 0, 4);
        const int i2 = clamp(index(s, OSC2_PITCH_OFFSET, L), 0, 4);
        const float semis = static_cast<float>((i2 - i1) * 12)
                          + s.getEngineering(OSC2_DETUNE, L) * 12.0f
                          + s.getEngineering(OSC2_FREQ_DC, L) * 24.0f;
        const int half = roundToInt(semis * 2.0f);
        if (half % 2 == 0 && half >= -48 && half <= 48) {
            out[0x23] = static_cast<uint8_t>(half / 2 + 25);
        } else {
            out[0x23] = half > 0 ? 50 : 0;
            out[0x24] = static_cast<uint8_t>(clamp(half > 0 ? half + 2 : half + 98, 0, 100));
        }
    }

    // LFO1 / LFO2 / pitch env
    out[0x10] = kJtToJpLfo1[clamp(index(s, LFO1_WAVEFORM, L), 0, 5)];
    out[0x11] = byte7(s, LFO1_FREQ, L);
    out[0x12] = byte7(s, LFO1_DELAY, L);
    out[0x13] = byte7(s, LFO2_FREQ, L);
    auto depth = [&](uint16_t id) {   // |raw - 64| * 2 imported: positive on the way back
        return clamp7u(64 + roundToInt(static_cast<float>(byte7(s, id, L)) / 2.0f));
    };
    out[0x19] = depth(LFO1_PITCH_DEPTH);
    out[0x1A] = depth(LFO2_PITCH_DEPTH);
    out[0x1B] = byte7(s, ENV_PITCH_DEPTH, L);
    out[0x1C] = byte7(s, ENV_PITCH_ATTACK, L);
    out[0x1D] = byte7(s, ENV_PITCH_DECAY, L);

    // filter
    {
        int t = 2, sl = 1;                                   // LPF -24
        if (index(s, FILTER_ENGINE, L) == 1) {               // VA (OBXa: LPF -24)
            const int v = clamp(index(s, FILTER_VA_TYPE, L), 0, 22);
            t = kJtToJpFilter[v][0]; sl = kJtToJpFilter[v][1];
        }
        out[0x27] = static_cast<uint8_t>(t);
        out[0x28] = static_cast<uint8_t>(sl);
    }
    out[0x29] = byte7(s, FILTER_CUTOFF, L);
    out[0x2A] = byte7(s, FILTER_RESONANCE, L);
    out[0x2B] = byte7(s, FILTER_KEY_TRACK, L);
    out[0x2C] = depth(LFO1_FILTER_DEPTH);
    out[0x2D] = depth(LFO2_FILTER_DEPTH);
    out[0x2E] = byte7(s, FILTER_ENV_AMOUNT, L);
    out[0x2F] = byte7(s, ENV_FILTER_ATTACK, L);
    out[0x30] = byte7(s, ENV_FILTER_DECAY, L);
    out[0x31] = byte7(s, ENV_FILTER_SUSTAIN, L);
    out[0x32] = byte7(s, ENV_FILTER_RELEASE, L);

    // amp
    out[0x33] = byte7(s, VOICE_AMP_LEVEL, L);
    out[0x34] = depth(LFO1_AMP_DEPTH);
    out[0x35] = depth(LFO2_AMP_DEPTH);
    out[0x36] = byte7(s, ENV_AMP_ATTACK, L);
    out[0x37] = byte7(s, ENV_AMP_DECAY, L);
    out[0x38] = byte7(s, ENV_AMP_SUSTAIN, L);
    out[0x39] = byte7(s, ENV_AMP_RELEASE, L);

    // tone, MFX, delay (PatchShared: the same on both layers)
    out[0x3B] = clamp7u(index(s, FX_BASS_GAIN, L) + 64);
    out[0x3C] = clamp7u(index(s, FX_TREBLE_GAIN, L) + 64);
    {
        const int mfx = clamp(index(s, FX_MOD_EFFECT, L), 0, 23);
        const bool distortion = mfx == 0 && byte7(s, FX_DRIVE, L) == 127;
        out[0x3D] = distortion ? 12u : kJtToJpMfx[mfx];
        out[0x3E] = (mfx == 0 && ! distortion) ? 0u : byte7(s, FX_MOD_MIX, L);
    }
    {
        const int dly = clamp(index(s, FX_DELAY_EFFECT, L), 0, 5);
        const uint8_t type = kJtToJpDelay[dly];
        out[0x3F] = type;
        // The import floors the time at 10 ms: the floor exports as 0, the
        // JP's own minimum.
        const float ms = s.getEngineering(FX_DELAY_TIME, L);
        out[0x40] = ms <= 10.0f ? 0u : clamp7u(jpDelayByte(ms * jpDelayDivisor(type)));
        out[0x41] = byte7(s, FX_DELAY_FEEDBACK, L);
        out[0x42] = dly == 0 ? 0u : byte7(s, FX_DELAY_MIX, L);
    }

    // performance controls
    out[0x43] = static_cast<uint8_t>(clamp(index(s, VOICE_BEND_RANGE, L), 0, 24));
    out[0x44] = static_cast<uint8_t>(clamp(index(s, VOICE_BEND_RANGE_DOWN, L), 0, 24));
    out[0x45] = s.getEngineering(GLIDE_ENABLE, L) >= 0.5f ? 1u : 0u;
    out[0x46] = byte7(s, GLIDE_TIME, L);
    out[0x47] = index(s, VOICE_POLY_MODE, L) > 0 ? 1u : 0u;
    out[0x48] = s.getEngineering(VOICE_LEGATO, L) >= 0.5f ? 1u : 0u;
}

JT_COLD void exportProgram(const ParameterStore& s, const Performance::Setup& su,
                           const char* name, Program& out)
{
    const bool single = su.perfMode == kSingle;
    const uint8_t upperLayer = single ? 0u : 1u;
    const uint8_t lowerLayer = single ? 1u : 0u;
    exportPatch(s, upperLayer, name, out.upper);
    exportPatch(s, lowerLayer, name, out.lower);

    memcpy(out.perf, kPerfDefault, kPerfBytes);
    out.perf[kPfMode]       = su.perfMode <= kSplit ? su.perfMode : static_cast<uint8_t>(kSingle);
    out.perf[kPfSplit]      = su.splitNote & 0x7Fu;
    out.perf[kPfBalance]    = su.balance & 0x7Fu;
    out.perf[kPfVoiceSplit] = su.voiceSplit <= 6 ? su.voiceSplit : 3u;
    if (su.midiChannelA != su.midiChannelB) {
        const uint8_t chU = single ? su.midiChannelA : su.midiChannelB;
        const uint8_t chL = single ? su.midiChannelB : su.midiChannelA;
        out.perf[kPfChUpper] = chU <= 16 ? chU : 0u;
        out.perf[kPfChLower] = chL <= 16 ? chL : 0u;
    }
    out.perf[kPfLfo1SyncUpper] = static_cast<uint8_t>(lfo1SyncToJp(index(s, LFO1_SYNC, upperLayer)));
    out.perf[kPfLfo1SyncLower] = static_cast<uint8_t>(lfo1SyncToJp(index(s, LFO1_SYNC, lowerLayer)));
    sanitise(out);
}

} // namespace JpMap
} // namespace JT
