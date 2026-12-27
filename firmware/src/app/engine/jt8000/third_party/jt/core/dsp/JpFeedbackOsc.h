// =============================================================================
// JpFeedbackOsc.h — JP-8000 "FEEDBACK OSC" (wave "JFBK")
// =============================================================================
//
// preenFM3 port: replaces the upstream block-count model.  Fitted on JE-8086
// recordings (C2 and C4; feedback 0/32/64/96/127, harmonics 0/64/127):
//   * zero feedback: a saw through a fixed-time high-pass (as upstream);
//   * feedback: an echo of the saw tuned to the note, delay = period / m,
//     m = 2 at Harmonics 0 up to 6 at maximum, strength from Feedback.
//
// Upstream model and this file: © 2026 Kris Bishop — MIT licensed.
// =============================================================================
#pragma once

#include <stdint.h>
#include <stddef.h>

#include "core/AudioConfig.h"

namespace JT {

class JpFeedbackOsc {
public:
    // Echo line length, int16.  Period / 2 fits down to 23 Hz.
    static constexpr size_t kLineSamples = 1024;

    void attachStorage(int16_t* line) { _line = line; _clear = true; }

    // --- control plane (block boundaries; all dirty-checked) ---
    void setFrequency(float hz);
    void setHarmonics(float k01);     // JP Ctrl1, 0..1 (OscSection's SHAPE value)
    void setFeedback(float fb01);     // JP Ctrl2, 0..1 (osc<n>.jfbk_feedback)

    void noteOn(float phase01);

    // --- audio plane ---
    // WRITES one block (replaces).  fmBuf optional (nullptr = off): pitch
    // x 2^(fm x fmOctaves), the same contract as SupersawOsc.
    void render(float* out, size_t n, const float* fmBuf, float fmOctaves);

private:
    void updateLaw();

    int16_t* _line = nullptr;         // owned by the platform, not us
    size_t   _write = 0;
    bool     _clear = true;           // line cleared at the next render

    float _freq     = 440.0f;
    float _harm     = 0.0f;
    float _fb       = 0.0f;
    bool  _lawDirty = true;

    float _inc   = 440.0f / kSampleRate;
    float _delay = 1.0f;              // echo delay, samples
    float _gain  = 0.0f;              // echo strength
    float _level = 1.0f;              // loudness compensation

    float _phase    = 0.0f;
    float _damp     = 0.0f;           // low-pass in the echo loop
    float _hpPrevIn = 0.0f;
    float _hpOut    = 0.0f;
};

} // namespace JT
