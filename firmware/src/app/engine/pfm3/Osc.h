/*
 * Copyright 2013 Xavier Hosxe
 *
 * Author: Xavier Hosxe (xavier . hosxe (at) gmail . com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#pragma once

#include <math.h>

#include "Matrix.h"
#include "Pfm3DspTables.h"
#include "SynthStateAware.h"

extern "C" {
extern float sinTable[];
}

struct OscState {
    float index;
    float frequency;
    float mainFrequencyPlusMatrix;
    float mainFrequency;
    float fromFrequency;
    float nextFrequency;
    // Level of the shape played by the current block.
    const struct WaveTable* waveTable;
};

extern const float exp2_harm[];

class Osc : public SynthStateAware {
public:
    Osc() {};
    virtual ~Osc() {};

    void init(SynthState* synthState, struct OscillatorParams* oscParams, DestinationEnum df);

    void newNote(struct OscState* oscState, float newNoteFrequency, float phase);
    float getNoteRealFrequencyEstimation(struct OscState* oscState, float newNoteFrequency);
    void glideToNote(struct OscState* oscState, float newNoteFrequency);
    void glideStep(struct OscState* oscState, float phase);

    inline void calculateFrequencyWithMatrix(struct OscState* oscState, Matrix* matrix, float expHarm) {
        oscState->mainFrequencyPlusMatrix = oscState->mainFrequency;
        oscState->mainFrequencyPlusMatrix *= expHarm;
        oscState->mainFrequencyPlusMatrix +=
            (oscState->mainFrequency * (matrix->getDestination(destFreq_) + matrix->getDestination(ALL_OSC_FREQ)) * .1f);
    }

    // Once per block, before any sample: picks the table of the operator and
    // keeps the phase when it changes.
    // The frequency is the note with its ratio and pitch bend; the matrix and the
    // FM do not count. The first table is used up to a limit, then each octave
    // above takes the next one, with half the harmonics:
    //   shape           first table up to   harmonics kept
    //   saw, square     299 Hz              80, 40, 20, 10, 5, 2
    //   sin zero, pos   1198 Hz             all, 10, 5, 2
    //   user 1 to 6     187 Hz              all (128), 64, 32, 16, 8, 4, 2
    // A modulator saw or square never has more than 20 harmonics (the others
    // alias in FM): its first table is the 20 one, used up to 1198 Hz.
    // Sine, sin square, noise and off have a single table.
    inline const struct WaveTable* selectWaveTable(struct OscState* oscState, float expHarm, bool modulator) {
        const int shape = (int)oscillator_->shape;
        const struct WaveTable* waveTable = &waveTables[shape];
        const struct WaveLevels& levels = waveLevels[shape];
        const float frequency = fabsf(oscState->mainFrequency * expHarm);
        float maxFrequency = levels.maxFrequency;
        int firstLevel = 0;
        if (modulator && (shape == OSC_SHAPE_SAW || shape == OSC_SHAPE_SQUARE)) {
            // The 20 harmonics level, two steps down.
            waveTable = &levels.tables[1];
            maxFrequency *= 4.0f;
            firstLevel = 2;
        }
        for (int l = firstLevel; l < levels.count && frequency > maxFrequency; l++) {
            waveTable = &levels.tables[l];
            maxFrequency *= 2.0f;
        }

        if (unlikely(waveTable != oscState->waveTable)) {
            if (oscState->waveTable != nullptr) {
                oscState->index *= oscState->waveTable->phaseMul * (waveTable->max + 1);
            }
            oscState->waveTable = waveTable;
        }
        if (unlikely(waveTable->useFreq == 0.0f)) {
            // Noise steps from sample to sample: no fraction, so no interpolation.
            oscState->index = floorf(oscState->index);
        }
        return waveTable;
    }

    // Reads the table at any position, also negative.
    static inline __attribute__((always_inline)) float readTable(const float* wave, int max, float position) {
        const float whole = floorf(position);
        const int index = (int)whole;
        const float sample = wave[index & max];
        return sample + (wave[(index + 1) & max] - sample) * (position - whole);
    }

    // Same, and brings the position back inside the table.
    static inline __attribute__((always_inline)) float readTableAndWrap(const float* wave, int max, float& position) {
        const float whole = floorf(position);
        const float fraction = position - whole;
        const int index = (int)whole & max;
        position = fraction + index;
        const float sample = wave[index];
        return sample + (wave[(index + 1) & max] - sample) * fraction;
    }

    inline float getNextSample(struct OscState* oscState, const struct WaveTable* waveTable) {
        float index = oscState->index + oscState->frequency * waveTable->precomputedValue + waveTable->floatToAdd;
        const float sample = readTableAndWrap(waveTable->table, waveTable->max, index);
        oscState->index = index;
        return sample;
    }

    inline float getPhase(struct OscState* oscState) {
        const struct WaveTable* waveTable = oscState->waveTable;
        return oscState->index * waveTable->phaseMul;
    }

    inline __attribute__((always_inline)) float getPhaseIncrement(struct OscState* oscState) {
        const struct WaveTable* waveTable = oscState->waveTable;
        return oscState->frequency * waveTable->precomputedValue + waveTable->floatToAdd;
    }

    // Sub-sample accurate hard sync of this (slave) oscillator on a master wrap.
    // Must be called after the master getNextSample() that wrapped and after this
    // slave frequency is set, before this slave getNextSample().
    inline __attribute__((always_inline)) void hardSyncToMaster(struct OscState* oscState, Osc* masterOsc, struct OscState* masterState,
                                                                float masterPhase) {
        const struct WaveTable* waveTable = oscState->waveTable;
        float masterIncrement = masterOsc->getPhaseIncrement(masterState) * masterState->waveTable->phaseMul;

        if (unlikely(!(masterIncrement > 0.0f))) {
            // Reversed phase: keep the legacy sample-rounded reset.
            oscState->index = masterPhase * waveTable->max;
            return;
        }

        // Fraction of the current sample elapsed since the master wrap (0..1).
        float elapsed = masterPhase / masterIncrement;
        if (elapsed > 1.0f) {
            elapsed = 1.0f;
        }
        // getNextSample() adds one full increment: pre-compensate so that the slave
        // phase after that call is exactly elapsed * increment. Offset by one table
        // length to keep the index positive.
        float slaveIncrement = getPhaseIncrement(oscState);
        oscState->index = (float)(waveTable->max + 1) + (elapsed - 1.0f) * slaveIncrement;
    }

    inline float* getNextBlock(struct OscState* oscState) {
        const struct WaveTable* waveTable = oscState->waveTable;
        int max = waveTable->max;
        const float* wave = waveTable->table;
        float freq = oscState->frequency * waveTable->precomputedValue + waveTable->floatToAdd;
        float fIndex = oscState->index;
        float* oscValuesToFill = oscValues[oscValuesCpt];
        oscValuesCpt++;
        oscValuesCpt &= 0x3;

        for (int k = 0; k < 32;) {
            fIndex += freq;
            oscValuesToFill[k++] = readTableAndWrap(wave, max, fIndex);

            fIndex += freq;
            oscValuesToFill[k++] = readTableAndWrap(wave, max, fIndex);

            fIndex += freq;
            oscValuesToFill[k++] = readTableAndWrap(wave, max, fIndex);

            fIndex += freq;
            oscValuesToFill[k++] = readTableAndWrap(wave, max, fIndex);
        }
        oscState->index = fIndex;
        return oscValuesToFill;
    };

    inline float* getNextBlockWithFeedbackAndEnveloppe(struct OscState* oscState, float feedback, float& env, float envInc,
                                                       float freqMultiplier, float* lastValue) {
        const struct WaveTable* waveTable = oscState->waveTable;
        int max = waveTable->max;
        const float* wave = waveTable->table;
        float freq = oscState->frequency * waveTable->precomputedValue + waveTable->floatToAdd;
        float fIndex = oscState->index;
        int iIndex;
        float* oscValuesToFill = oscValues[4];

        lastValue[2] = .95f * lastValue[2] + feedback * .05f;
        float phaseModulationAmplitude = lastValue[2] * ((float)max) * .5f;

        float localLastValue0 = lastValue[0];
        float localLastValue1 = lastValue[1];
        float prevValue = lastValue[3];

        // Optimisation to avoid multiple freqMultiplier in the loop
        float localEnvM = env * freqMultiplier;
        float envIncM = envInc * freqMultiplier;
        for (int k = 0; k < 32; k++) {
            fIndex += freq;
            iIndex = floorf(fIndex);
            fIndex -= iIndex;
            iIndex &= max;
            fIndex += iIndex;

            // Average of the last two outputs: a single one oscillates (noise) at high feedback
            float newValue = readTable(wave, max, fIndex + (localLastValue0 + prevValue) * .5f * phaseModulationAmplitude);
            prevValue = localLastValue0;
            // Get rid of DC offset
            localLastValue0 = newValue - localLastValue1 + .99525f * localLastValue0;
            localLastValue1 = newValue;

            oscValuesToFill[k] = localLastValue0 * localEnvM;
            localEnvM += envIncM;
        }
        lastValue[0] = localLastValue0;
        lastValue[1] = localLastValue1;
        lastValue[3] = prevValue;

        // update env
        env += envInc * 32;

        oscState->index = fIndex;
        return oscValuesToFill;
    }

private:
    DestinationEnum destFreq_;
    static float* oscValues[5];
    static int oscValuesCpt;
    OscillatorParams* oscillator_;
};
