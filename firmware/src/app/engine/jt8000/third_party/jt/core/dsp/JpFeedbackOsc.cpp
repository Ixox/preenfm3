// =============================================================================
// JpFeedbackOsc.cpp — implementation (model described in the .h)
// Upstream model and this file: © 2026 Kris Bishop — MIT licensed.
// =============================================================================

#include "core/dsp/JpFeedbackOsc.h"

#include <cmath>     // floorf

#include "core/dsp/FastMath.h"

namespace JT {

namespace {

constexpr float kSawLevel = 1.0f / 1.4f;

// Fixed-time high-pass measured on the JP: tau = 1.92 ms.
constexpr float kHpTau = 1.92e-3f;
constexpr float kHpA   = kHpTau / (kHpTau + 1.0f / kSampleRate);

inline float clampf(float v, float lo, float hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

} // namespace

void JpFeedbackOsc::setFrequency(float hz)
{
    if (hz == _freq) return;
    _freq = hz;
    _lawDirty = true;
}

void JpFeedbackOsc::setHarmonics(float k01)
{
    k01 = clampf(k01, 0.0f, 1.0f);
    if (k01 == _harm) return;
    _harm = k01;
    _lawDirty = true;
}

void JpFeedbackOsc::noteOn(float phase01)
{
    _phase    = phase01 - floorf(phase01);
    _hpPrevIn = 0.0f;
    _hpOut    = 0.0f;
}

void JpFeedbackOsc::updateLaw()
{
    _lawDirty = false;
    _inc   = clampf(_freq, 1.0f, kSampleRate * 0.45f) / kSampleRate;
    _level = 1.0f + 1.6f * clampf(_harm, 0.0f, 0.5f);
}

void JpFeedbackOsc::render(float* out, size_t n, const float* fmBuf, float fmOctaves)
{
    if (_lawDirty) updateLaw();

    const float level = _level * kSawLevel;

    float ph   = _phase;
    float hpIn = _hpPrevIn;
    float hp   = _hpOut;

    for (size_t i = 0; i < n; ++i) {
        float mul = 1.0f;
        if (fmBuf != nullptr) mul = FastMath::fastPow2(fmBuf[i] * fmOctaves);

        ph += _inc * mul;
        if (ph >= 1.0f) ph -= floorf(ph);
        const float v = (2.0f * ph - 1.0f) * level;

        hp   = kHpA * (hp + v - hpIn);
        hpIn = v;
        out[i] = hp;
    }

    _phase    = ph;
    _hpPrevIn = hpIn;
    _hpOut    = hp;
}

} // namespace JT
