// =============================================================================
// JpFeedbackOsc.cpp — implementation (model described in the .h)
// Upstream model and this file: © 2026 Kris Bishop — MIT licensed.
// =============================================================================

#include "core/dsp/JpFeedbackOsc.h"

#include <cmath>     // sqrtf, floorf
#include <cstring>   // memset

#include "core/dsp/FastMath.h"

namespace JT {

namespace {

constexpr float kSawLevel = 1.0f / 1.4f;

// Fixed-time high-pass measured on the JP: tau = 1.92 ms.
constexpr float kHpTau = 1.92e-3f;
constexpr float kHpA   = kHpTau / (kHpTau + 1.0f / kSampleRate);

constexpr float kDamp = 0.1f;

// Echo strength at Feedback 0, 32, 64, 96, 127.
const float kGainAxis[5] JT_FLASH_DATA = { 0.0f, 32.0f / 127.0f, 64.0f / 127.0f,
                                           96.0f / 127.0f, 1.0f };
const float kGain[5]     JT_FLASH_DATA = { 0.0f, 0.60f, 0.85f, 0.90f, 0.92f };

// The line holds +/-8 in int16.
constexpr float kToLine   = 32767.0f / 8.0f;
constexpr float kFromLine = 8.0f / 32767.0f;

inline float clampf(float v, float lo, float hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

// A note starts with the echo already settled, as on the JP: built up from an
// empty line it is 10 dB quieter for the first tenth of a second.
//   w(phi) = sum(g^j * saw(phi - j/M)) / (1 - g^M),  j < M = echoes per period
void primeEcho(int16_t* line, size_t write, float phase, float inc, float delay, float g)
{
    constexpr size_t len = JpFeedbackOsc::kLineSamples;
    memset(line, 0, len * sizeof(int16_t));
    if (g <= 0.0f) return;

    const float step  = delay * inc;                     // phase of one echo
    const int   terms = (int)(1.0f / step + 0.5f);       // 2..6
    float gn = 1.0f;
    for (int j = 0; j < terms; ++j) gn *= g;
    const float norm = 1.0f / (1.0f - gn);

    // Only what the echo reads, with room for a downward pitch envelope.
    size_t count = (size_t)(delay * 1.25f) + 4;
    if (count > len) count = len;

    for (size_t k = 1; k <= count; ++k) {
        const float ph = phase - (float)(k - 1) * inc;
        float w = 0.0f, gj = 1.0f;
        for (int j = 0; j < terms; ++j) {
            float p = ph - (float)j * step;
            p -= floorf(p);
            w  += gj * (2.0f * p - 1.0f);
            gj *= g;
        }
        line[(write - k) & (len - 1)] = (int16_t)(clampf(w * norm, -8.0f, 8.0f) * kToLine);
    }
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

void JpFeedbackOsc::setFeedback(float fb01)
{
    fb01 = clampf(fb01, 0.0f, 1.0f);
    if (fb01 == _fb) return;
    _fb = fb01;
    _lawDirty = true;
}

void JpFeedbackOsc::noteOn(float phase01)
{
    _phase    = phase01 - floorf(phase01);
    _damp     = 0.0f;
    _hpPrevIn = 0.0f;
    _hpOut    = 0.0f;
    _clear    = true;
}

void JpFeedbackOsc::updateLaw()
{
    _lawDirty = false;
    const float hz = clampf(_freq, 1.0f, kSampleRate * 0.45f);
    _inc = hz / kSampleRate;

    const float m = 2.0f + 4.0f * _harm;
    _delay = clampf(kSampleRate / (hz * m), 1.0f, (float)(kLineSamples - 2));

    int i = 0;
    while (i < 3 && _fb > kGainAxis[i + 1]) ++i;
    const float t = (_fb - kGainAxis[i]) / (kGainAxis[i + 1] - kGainAxis[i]);
    float g = kGain[i] + (kGain[i + 1] - kGain[i]) * t;
    // The upper half of Harmonics also weakens the echo.
    if (_harm > 0.5f) g *= 1.0f - 1.1f * (_harm - 0.5f);

    _gain  = (_line != nullptr) ? g : 0.0f;
    _level = sqrtf(1.0f - _gain * _gain);
    // Fewer harmonics resonate when Harmonics is up: less to compensate.
    _level *= 1.0f + 1.6f * clampf(_harm, 0.0f, 0.5f);
}

void JpFeedbackOsc::render(float* out, size_t n, const float* fmBuf, float fmOctaves)
{
    if (_lawDirty) updateLaw();
    if (_clear && _line != nullptr) {
        _clear = false;
        primeEcho(_line, _write, _phase, _inc, _delay, _gain);
        if (_gain > 0.0f) {
            _damp     = (float)_line[(_write - (size_t)_delay) & (kLineSamples - 1)] * kFromLine;
            _hpPrevIn = (float)_line[(_write - 1) & (kLineSamples - 1)] * kFromLine
                        * _level * kSawLevel;
        }
    }

    const float g     = _gain;
    const float level = _level * kSawLevel;

    float  ph   = _phase;
    float  damp = _damp;
    float  hpIn = _hpPrevIn;
    float  hp   = _hpOut;
    size_t wr   = _write;

    for (size_t i = 0; i < n; ++i) {
        float mul = 1.0f;
        if (fmBuf != nullptr) mul = FastMath::fastPow2(fmBuf[i] * fmOctaves);

        ph += _inc * mul;
        if (ph >= 1.0f) ph -= floorf(ph);
        float v = 2.0f * ph - 1.0f;

        if (g > 0.0f) {
            // The echo follows pitch modulation.
            float d = (fmBuf != nullptr) ? _delay / mul : _delay;
            d = clampf(d, 1.0f, (float)(kLineSamples - 2));
            const size_t di   = (size_t)d;
            const float  frac = d - (float)di;
            const float  a = (float)_line[(wr - di) & (kLineSamples - 1)];
            const float  b = (float)_line[(wr - di - 1) & (kLineSamples - 1)];
            const float  tap = (a + (b - a) * frac) * kFromLine;

            damp = (1.0f - kDamp) * tap + kDamp * damp;
            v += g * damp;
            _line[wr] = (int16_t)(clampf(v, -8.0f, 8.0f) * kToLine);
            wr = (wr + 1) & (kLineSamples - 1);
        }

        v *= level;
        hp   = kHpA * (hp + v - hpIn);
        hpIn = v;
        out[i] = hp;
    }

    _phase    = ph;
    _damp     = damp;
    _hpPrevIn = hpIn;
    _hpOut    = hp;
    _write    = wr;
}

} // namespace JT
