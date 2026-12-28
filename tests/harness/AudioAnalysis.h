#ifndef AUDIO_ANALYSIS_H_
#define AUDIO_ANALYSIS_H_

#include <string>
#include <vector>

// Everything below this level counts as silence.
static const float kFloorDb = -70.0f;

float rmsDb(const float* samples, size_t count);

// Pitch by autocorrelation, searched within a fifth of expectedHz.
double measurePitch(const std::vector<float>& audio, double sampleRate, double expectedHz);
double cents(double measuredHz, double expectedHz);

/*
 * The sound as a table that survives a compiler change: one row every 20 ms
 * with the level of both channels and the energy of 24 bands (50 Hz to 20 kHz),
 * all in dB.
 */
struct Fingerprint {
    static const int kBands = 24;
    static const int kColumns = 2 + kBands;
    std::vector<std::vector<float> > rows;

    static Fingerprint of(const std::vector<float>& left, const std::vector<float>& right, double sampleRate);
    bool load(const std::string& path);
    bool save(const std::string& path) const;
    // Empty when both match, else a description of the first difference and of
    // the largest one.
    std::string compare(const Fingerprint& reference, float levelToleranceDb, float bandToleranceDb) const;
};

#endif
