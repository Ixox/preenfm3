#include "AudioAnalysis.h"

#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

static const double kPi = 3.14159265358979323846;
static const int kFftSize = 2048;
static const int kHopMs = 20;

static float toDb(double power) {
    const double db = 10.0 * std::log10(power + 1e-20);
    return db < kFloorDb ? kFloorDb : (float)db;
}

float rmsDb(const float* samples, size_t count) {
    double sum = 0;
    for (size_t i = 0; i < count; i++) {
        sum += (double)samples[i] * samples[i];
    }
    return toDb(count > 0 ? sum / count : 0);
}

double cents(double measuredHz, double expectedHz) {
    return 1200.0 * std::log2(measuredHz / expectedHz);
}

double measurePitch(const std::vector<float>& audio, double sampleRate, double expectedHz) {
    const size_t window = audio.size() / 2;
    const double period = sampleRate / expectedHz;
    // Normalised correlation of the window with itself `lag` samples later.
    auto correlation = [&](size_t lag) {
        double cross = 0, a = 0, b = 0;
        for (size_t i = 0; i < window; i++) {
            const double x = audio[i], y = audio[i + lag];
            cross += x * y;
            a += x * x;
            b += y * y;
        }
        return cross / std::sqrt(a * b + 1e-20);
    };
    auto refine = [&](double low, double high) {
        size_t best = (size_t)low;
        double bestValue = -2;
        for (size_t lag = (size_t)low; lag <= (size_t)high; lag++) {
            const double value = correlation(lag);
            if (value > bestValue) {
                bestValue = value;
                best = lag;
            }
        }
        const double before = correlation(best - 1), after = correlation(best + 1);
        const double curve = before - 2 * bestValue + after;
        return best + (curve != 0 ? 0.5 * (before - after) / curve : 0);
    };
    // One period first, then over more and more periods for the precision.
    double measured = refine(period / 1.25, period * 1.25);
    for (int periods = 4; periods <= 16 && measured * (periods + 1) < window; periods *= 4) {
        measured = refine(measured * periods - 3, measured * periods + 3) / periods;
    }
    return sampleRate / measured;
}

static void fft(std::vector<std::complex<double> >& x) {
    const size_t n = x.size();
    for (size_t i = 1, j = 0; i < n; i++) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(x[i], x[j]);
        }
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const std::complex<double> step = std::polar(1.0, -2 * kPi / len);
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w = 1;
            for (size_t k = 0; k < len / 2; k++) {
                const std::complex<double> u = x[i + k], v = x[i + k + len / 2] * w;
                x[i + k] = u + v;
                x[i + k + len / 2] = u - v;
                w *= step;
            }
        }
    }
}

Fingerprint Fingerprint::of(const std::vector<float>& left, const std::vector<float>& right, double sampleRate) {
    Fingerprint print;
    const size_t hop = (size_t)(sampleRate * kHopMs / 1000);
    std::vector<std::complex<double> > spectrum(kFftSize);
    for (size_t start = 0; start + kFftSize <= left.size(); start += hop) {
        std::vector<float> row;
        row.push_back(rmsDb(&left[start], hop));
        row.push_back(rmsDb(&right[start], hop));

        double windowPower = 0;
        for (int i = 0; i < kFftSize; i++) {
            const double hann = 0.5 - 0.5 * std::cos(2 * kPi * i / kFftSize);
            spectrum[i] = 0.5 * (left[start + i] + right[start + i]) * hann;
            windowPower += hann * hann;
        }
        fft(spectrum);
        double edge = 50.0;
        const double ratio = std::pow(20000.0 / 50.0, 1.0 / kBands);
        for (int b = 0; b < kBands; b++) {
            const double next = edge * ratio;
            double power = 0;
            for (int bin = 1; bin < kFftSize / 2; bin++) {
                const double frequency = bin * sampleRate / kFftSize;
                // The first bands are narrower than a bin: weight the bins by
                // their distance so that none of them is empty.
                const double centre = std::sqrt(edge * next), width = std::fmax(next - edge, 1.5 * sampleRate / kFftSize);
                const double distance = std::fabs(frequency - centre) / width;
                if (distance < 1) {
                    power += std::norm(spectrum[bin]) * (1 - distance);
                }
            }
            row.push_back(toDb(2 * power / (windowPower * kFftSize)));
            edge = next;
        }
        print.rows.push_back(row);
    }
    return print;
}

bool Fingerprint::load(const std::string& path) {
    std::ifstream file(path.c_str());
    if (!file) {
        return false;
    }
    rows.clear();
    std::string line;
    while (std::getline(file, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        std::istringstream values(line);
        std::vector<float> row;
        float value;
        values >> value; // time, for the reader
        while (values >> value) {
            row.push_back(value);
        }
        if (row.size() != (size_t)kColumns) {
            return false;
        }
        rows.push_back(row);
    }
    return !rows.empty();
}

bool Fingerprint::save(const std::string& path) const {
    FILE* file = fopen(path.c_str(), "w");
    if (file == nullptr) {
        return false;
    }
    fprintf(file, "# ms, level left and right, then %d bands from 50 Hz to 20 kHz, in dB. See tests/README.md\n", kBands);
    for (size_t r = 0; r < rows.size(); r++) {
        fprintf(file, "%d", (int)r * kHopMs);
        for (size_t c = 0; c < rows[r].size(); c++) {
            fprintf(file, " %.1f", rows[r][c]);
        }
        fprintf(file, "\n");
    }
    fclose(file);
    return true;
}

static std::string columnName(int column) {
    if (column < 2) {
        return column == 0 ? "left level" : "right level";
    }
    const double centre = 50.0 * std::pow(400.0, (column - 2 + 0.5) / Fingerprint::kBands);
    std::ostringstream name;
    name << "band around " << (int)centre << " Hz";
    return name.str();
}

std::string Fingerprint::compare(const Fingerprint& reference, float levelToleranceDb, float bandToleranceDb) const {
    std::ostringstream report;
    if (rows.size() != reference.rows.size()) {
        report << "length differs: " << rows.size() * kHopMs << " ms instead of " << reference.rows.size() * kHopMs << " ms";
        return report.str();
    }
    int differences = 0;
    float worst = 0;
    std::string first, largest;
    for (size_t r = 0; r < rows.size(); r++) {
        for (int c = 0; c < kColumns; c++) {
            const float delta = std::fabs(rows[r][c] - reference.rows[r][c]);
            if (delta <= (c < 2 ? levelToleranceDb : bandToleranceDb)) {
                continue;
            }
            std::ostringstream where;
            where << "at " << r * kHopMs << " ms, " << columnName(c) << ": " << rows[r][c] << " dB instead of " << reference.rows[r][c] << " dB";
            if (differences++ == 0) {
                first = where.str();
            }
            if (delta > worst) {
                worst = delta;
                largest = where.str();
            }
        }
    }
    if (differences > 0) {
        report << differences << " values differ. First " << first << ". Largest " << largest;
    }
    return report.str();
}
