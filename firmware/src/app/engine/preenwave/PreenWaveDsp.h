/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef PREENWAVE_DSP_H_
#define PREENWAVE_DSP_H_

#include <stdint.h>

#include "Common.h"
#include "PreenWaveParams.h"

#define PW_MAX_VOICES 16
#define PW_UNISON_MAX 7
#define PW_FRAMES     24
#define PW_LEVELS     8
// Samples of one frame, levels 1 to 7: 512 + 256 + 128 + 4 * 64, each level followed
// by a copy of its first sample. Same layout as tools/gen_wavetables.py.
#define PW_FRAME_SIZE 1159
#define PW_TABLE_SIZE (PW_FRAMES * PW_FRAME_SIZE)
// Level 0, for the low notes, is apart: only the bright factory tables have it.
#define PW_LOW_FRAME_SIZE 1025
#define PW_LOW_TABLE_SIZE (PW_FRAMES * PW_LOW_FRAME_SIZE)
// Notes of an MPE channel.
#define PW_MPE_BEND_OCTAVES 4.0f

// A connection that is used. The amount is a part of the knob of the target.
struct PreenWaveConnection {
    uint8_t slot;
    uint8_t source;
    uint8_t dest;
    float amount;
    float smooth; // per block, 1 = no smoothing
};

// Each stage goes in one block a part `coef` of the way to a point beyond its
// end, which gives the curve.
struct PreenWaveEnvPatch {
    float attackTarget, attackCoef;
    float sustain;
    float decayTarget, decayCoef;
    float releaseTarget, releaseCoef; // target for a level of 1
    float velocity;
};

struct PreenWaveLfoPatch {
    float point[PW_LFO_POINTS + 1]; // the last one is the first one again
    float bend;                     // 1 = straight lines
    int mode;
    float cyclesPerBeat;
    // The LFO common to all the notes.
    float phase;
    float value;
};

struct PreenWaveOscPatch {
    const int16_t* table;
    const int16_t* lowTable; // level 0 of the table, or nullptr
    bool active; // heard, or modulating the other one
    bool silent; // its file is not loaded yet
    // They go to the knobs in about 20 ms.
    float position, positionKnob;
    float level;
    int warp;
    float warpAmount, warpKnob;
    float pan;
    float detune;
    float width;
    bool widthMoves; // a connection modulates it
    float ratio;     // tuning
};

// Values derived from the parameters, shared by the voices of an instrument.
struct PreenWavePatch {
    PreenWaveOscPatch osc[2];
    float sub;
    int subWave;
    float noise;
    int filterType;
    float cutoff;
    float reso;
    float drive;
    float keyTrack;
    float filterMix;
    float volume;
    PreenWaveEnvPatch env[3];
    PreenWaveLfoPatch lfo[3];
    float macro[PW_MACROS];
    PreenWaveConnection connection[PW_CONNECTIONS];
    int connections;
    float beatsPerBlock;
    // Controllers, 0 to 1, or -1 to 1 for the bend.
    float wheel, pressure, bend, slide;
    float bendOctaves;
};

enum PreenWaveEnvStage { PW_ENV_ATTACK = 0, PW_ENV_DECAY, PW_ENV_SUSTAIN, PW_ENV_RELEASE };

struct PreenWaveVoice {
    uint32_t phase[2][PW_UNISON_MAX];
    uint32_t subPhase;
    uint32_t noiseSeed;
    float frequency; // cycles per sample
    float velocity;
    float note; // -1..1
    // Octaves from the note, back to 0 in steps of one block.
    float glide, glideInc;
    uint8_t copies[2];
    uint8_t envStage[3];
    float envLevel[3];
    float envFrom[3]; // level when the key was released
    float lfoPhase[3];
    // Controllers of this note only.
    float pressure, bend, slide;
    // End of the previous block, start of the ramps of the next one.
    bool started;
    bool fading; // stolen: silent at the end of the next block
    float position[2];
    float oscGain[2][2]; // left, right
    float width[2];
    float subLevel, noiseLevel;
    float drive;
    float wet, dry;
    float amp;
    float filterCoef[2];
    float smoothed[PW_CONNECTIONS];
    float filterState[2][4];      // left, right
    float modulatorA[BLOCK_SIZE]; // previous block of A, for the FM of B
    // For the pictures of the editor.
    float warpAmount[2];
    float cutoff;
    float reso;
    float mod[PW_DST_COUNT];
};

// Part of the way done in one block, for a value that arrives in `seconds`.
float preenWaveBlockCoef(float seconds);
void preenWaveSetEnvelope(PreenWaveEnvPatch& env, const float* params);
// How bent the attack is, then the decay and the release, for a Curve of -1 to 1.
float preenWaveAttackBend(float curve);
float preenWaveDecayBend(float curve);
void preenWaveSetLfo(PreenWaveLfoPatch& lfo, const float* params);
float preenWaveLfoValue(const PreenWaveLfoPatch& lfo, float phase);
// Once per block and per instrument.
void preenWaveMoveLfos(PreenWavePatch& patch);

void preenWaveStart(PreenWaveVoice& voice, float frequency, float velocity, float note, int copiesA, int copiesB);
// The pitch goes from `from`, a frequency like the one of the voice, to the note.
void preenWaveGlide(PreenWaveVoice& voice, float from, float seconds);
void preenWaveRelease(PreenWaveVoice& voice);
// Fades to silence in one block.
void preenWaveFade(PreenWaveVoice& voice);
// One cycle of a table for the pictures: first the place to read for each of the
// n + 1 points, once for all the frames, then the values, -1 to 1.
void preenWaveShapeIndex(int warp, float amount, uint16_t* index, int n);
void preenWaveShape(const int16_t* table, float position, const uint16_t* index, float* out, int n);

// Renders BLOCK_SIZE stereo samples. Returns false when the release or the fade is over.
bool preenWaveRender(PreenWaveVoice& voice, const PreenWavePatch& patch, float* out);

#endif
