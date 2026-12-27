// =============================================================================
// JpFeedbackOsc.h — JP-8000 "FEEDBACK OSC" (wave "JFBK")
// =============================================================================
//
// preenFM3 port: a plain saw.  The JP-8000 adds an echo tuned to the note; its
// 32 KB of delay lines did not fit in RAM, so it was removed.  Harmonics only
// changes the level, Feedback does nothing.
//
// Upstream model and this file: © 2026 Kris Bishop — MIT licensed.
// =============================================================================
#pragma once

#include <stddef.h>

#include "core/AudioConfig.h"

namespace JT {

class JpFeedbackOsc {
public:
    // --- control plane (block boundaries; all dirty-checked) ---
    void setFrequency(float hz);
    void setHarmonics(float k01);     // JP Ctrl1, 0..1 (OscSection's SHAPE value)
    void setFeedback(float) {}        // JP Ctrl2: unused without the echo

    void noteOn(float phase01);

    // --- audio plane ---
    // WRITES one block (replaces).  fmBuf optional (nullptr = off): pitch
    // x 2^(fm x fmOctaves), the same contract as SupersawOsc.
    void render(float* out, size_t n, const float* fmBuf, float fmOctaves);

private:
    void updateLaw();

    float _freq     = 440.0f;
    float _harm     = 0.0f;
    bool  _lawDirty = true;

    float _inc   = 440.0f / kSampleRate;
    float _level = 1.0f;              // loudness compensation

    float _phase    = 0.0f;
    float _hpPrevIn = 0.0f;
    float _hpOut    = 0.0f;
};

} // namespace JT
