/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

/*
 * DX7 engine state and adapters.
 *
 * The DX7 headers are only included here to keep the vendored MSFA headers
 * out of the rest of the firmware.
 */

#include "Dx7Engine.h"
#include "engine/common/VoiceMemory.h"
#include <new>
#include "Dx7Params.h"
#include "controllers.h"
#include "dx7note.h"
#include "fm_core.h"
#include "lfo.h"
#include "synth.h"
#include "tuning.h"

// DX7's Q24 output is quieter than PFM3's. Apply a linear gain while
// converting to float; the final mixer clamps before the DAC, so there is
// headroom here. Override with -DDX7_OUTPUT_GAIN=...
#ifndef DX7_OUTPUT_GAIN
#define DX7_OUTPUT_GAIN 2.0f
#endif

FmCore dx7Core;

static TuningState* dx7Tuning;

// DX7 function parameters (group 2). Stored per timbre, not part of the voice
// program; only changed through SysEx or the mapped CCs.
struct Dx7FunctionParams {
    uint8_t monoPoly;
    uint8_t pitchBendRange;
    uint8_t pitchBendStep;
    uint8_t portamentoMode;
    uint8_t portamentoGliss;
    uint8_t portamentoTime;
    uint8_t modWheelRange;
    uint8_t modWheelAssign;
    uint8_t footRange;
    uint8_t footAssign;
    uint8_t breathRange;
    uint8_t breathAssign;
    uint8_t aftertouchRange;
    uint8_t aftertouchAssign;
};

struct Dx7TimbreState {
    Controllers controllers;
    Lfo lfo;
    Dx7FunctionParams function;
    int32_t lfoValue;
    int32_t lfoDelay;
    uint8_t blockPhase;
};

struct Dx7VoiceState {
    Dx7Note noteObj;
    int32_t buffer[N];
    uint8_t bufferPos;
    bool active;
    bool released;
    uint8_t note;
    uint8_t velocity;

    Dx7VoiceState();
};

static Dx7TimbreState dx7TimbreStates[NUMBER_OF_TIMBRES] __attribute__((section(".ram_d1")));

Dx7VoiceState* getDx7VoiceState(int index) {
    return &voiceMemory<Dx7VoiceState>(index);
}

void dx7VoiceBind(int index) {
    if (takeVoiceMemory(index, SYNTH_ENGINE_DX7)) {
        new (getDx7VoiceState(index)) Dx7VoiceState();
    }
}

Dx7TimbreState* getDx7TimbreState(int index) {
    return dx7TimbreStates + index;
}

Dx7VoiceState::Dx7VoiceState() : noteObj(dx7Tuning, nullptr), bufferPos(N), active(false), released(false), note(0), velocity(0) {
    for (int i = 0; i < N; i++) {
        buffer[i] = 0;
    }
}

static void dx7ApplyAssign(FmMod& mod, uint8_t range, uint8_t assign) {
    mod.range = range;
    mod.pitch = (assign & 0x01) != 0;
    mod.amp = (assign & 0x02) != 0;
    mod.eg = (assign & 0x04) != 0;
}

static void dx7TimbreApplyFunctionParams(Dx7TimbreState* state) {
    Controllers& controllers = state->controllers;
    const Dx7FunctionParams& f = state->function;

    controllers.pitch_range_up = f.pitchBendRange;
    controllers.pitch_range_dn = f.pitchBendRange;
    controllers.pitch_step = f.pitchBendStep;
    controllers.portamento_cc = f.portamentoTime;
    controllers.portamento_gliss_cc = f.portamentoGliss != 0;

    dx7ApplyAssign(controllers.wheel, f.modWheelRange, f.modWheelAssign);
    dx7ApplyAssign(controllers.foot, f.footRange, f.footAssign);
    dx7ApplyAssign(controllers.breath, f.breathRange, f.breathAssign);
    dx7ApplyAssign(controllers.at, f.aftertouchRange, f.aftertouchAssign);

    controllers.refresh();
}

void dx7TimbreInit(Dx7TimbreState* state) {
    Controllers& controllers = state->controllers;

    controllers.pitch_cc = 0x2000;
    controllers.amp_mod = 0;
    controllers.pitch_mod = 0;
    controllers.eg_mod = 127;
    controllers.aftertouch_cc = 0;
    controllers.breath_cc = 0;
    controllers.foot_cc = 0;
    controllers.modwheel_cc = 0;
    controllers.portamento_enable_cc = false;
    controllers.masterTune = 0;
    controllers.mpeEnabled = false;
    controllers.mpePitchBendRange = 24;
    controllers.core = &dx7Core;

    // DX7 function defaults: poly, +-3 semitone bend, mod wheel assigned to
    // LFO pitch modulation, other controllers unassigned.
    Dx7FunctionParams& f = state->function;
    f.monoPoly = 0;
    f.pitchBendRange = 3;
    f.pitchBendStep = 0;
    f.portamentoMode = 0;
    f.portamentoGliss = 0;
    f.portamentoTime = 0;
    f.modWheelRange = 99;
    f.modWheelAssign = 0x01;
    f.footRange = 0;
    f.footAssign = 0;
    f.breathRange = 0;
    f.breathAssign = 0;
    f.aftertouchRange = 0;
    f.aftertouchAssign = 0;

    dx7TimbreApplyFunctionParams(state);

    state->lfoValue = 1 << 23;
    state->lfoDelay = 1 << 24;
    state->blockPhase = 0;
}

void dx7TimbreSetFunctionParam(Dx7TimbreState* state, uint8_t param, uint8_t value) {
    Dx7FunctionParams& f = state->function;

    switch (param) {
    case DX7_FUNC_MONO_POLY:
        f.monoPoly = value > 0;
        break;
    case DX7_FUNC_PITCH_BEND_RANGE:
        f.pitchBendRange = value > 12 ? 12 : value;
        break;
    case DX7_FUNC_PITCH_BEND_STEP:
        f.pitchBendStep = value > 12 ? 12 : value;
        break;
    case DX7_FUNC_PORTAMENTO_MODE:
        f.portamentoMode = value > 0;
        break;
    case DX7_FUNC_PORTAMENTO_GLISS:
        f.portamentoGliss = value > 0;
        break;
    case DX7_FUNC_PORTAMENTO_TIME:
        f.portamentoTime = value > 99 ? 99 : value;
        break;
    case DX7_FUNC_MOD_WHEEL_RANGE:
        f.modWheelRange = value > 99 ? 99 : value;
        break;
    case DX7_FUNC_MOD_WHEEL_ASSIGN:
        f.modWheelAssign = value & 0x07;
        break;
    case DX7_FUNC_FOOT_RANGE:
        f.footRange = value > 99 ? 99 : value;
        break;
    case DX7_FUNC_FOOT_ASSIGN:
        f.footAssign = value & 0x07;
        break;
    case DX7_FUNC_BREATH_RANGE:
        f.breathRange = value > 99 ? 99 : value;
        break;
    case DX7_FUNC_BREATH_ASSIGN:
        f.breathAssign = value & 0x07;
        break;
    case DX7_FUNC_AFTERTOUCH_RANGE:
        f.aftertouchRange = value > 99 ? 99 : value;
        break;
    case DX7_FUNC_AFTERTOUCH_ASSIGN:
        f.aftertouchAssign = value & 0x07;
        break;
    default:
        return;
    }

    dx7TimbreApplyFunctionParams(state);
}

bool dx7TimbreIsMono(Dx7TimbreState* state) {
    return state != nullptr && state->function.monoPoly != 0;
}

void dx7TimbreSetFootController(Dx7TimbreState* state, float value) {
    state->controllers.foot_cc = (int)(value * 127.0f);
    state->controllers.refresh();
}

void dx7TimbreSetPortamentoEnable(Dx7TimbreState* state, bool enable) {
    state->controllers.portamento_enable_cc = enable;
    state->controllers.refresh();
}

void dx7TimbreKeyDown(Dx7TimbreState* state) {
    state->lfo.keydown();
}

void dx7TimbreNextBlock(Dx7TimbreState* state) {
    if (state->blockPhase == 0) {
        state->lfoValue = state->lfo.getsample();
        state->lfoDelay = state->lfo.getdelay();
    }
    state->blockPhase ^= 1;
}

void dx7TimbreLoadProgram(Dx7TimbreState* state, const uint8_t* program) {
    state->lfo.reset(program + 137);
}

void dx7TimbreSetController(Dx7TimbreState* state, enum SourceEnum source, float value) {
    Controllers& controllers = state->controllers;

    switch (source) {
    case MATRIX_SOURCE_PITCHBEND:
        controllers.pitch_cc = 8192 + (int)(value * 8192.0f);
        break;
    case MATRIX_SOURCE_MODWHEEL:
        controllers.modwheel_cc = (int)(value * 127.0f);
        break;
    case MATRIX_SOURCE_AFTERTOUCH:
        controllers.aftertouch_cc = (int)(value * 127.0f);
        break;
    case MATRIX_SOURCE_BREATH:
        controllers.breath_cc = (int)(value * 127.0f);
        break;
    default:
        return;
    }
    controllers.refresh();
}

void dx7VoiceStart(Dx7VoiceState* state, const uint8_t* program, uint8_t note, uint8_t velocity, uint8_t channel, Dx7TimbreState* ts,
                   bool voiceStolen) {
    state->noteObj.tuning_state_ = dx7Tuning;
    state->noteObj.init(program, note, velocity, channel, &ts->controllers);

    // Oscillator key sync (program byte 136). Do not sync a stolen voice:
    // restarting its phases would click. Dexed does the same.
    if (program[136] != 0 && !voiceStolen) {
        state->noteObj.oscSync();
    }

    for (int i = 0; i < N; i++) {
        state->buffer[i] = 0;
    }
    state->bufferPos = N;
    state->active = true;
    state->released = false;
    state->note = note;
    state->velocity = velocity;
}

void dx7VoiceStartMono(Dx7VoiceState* state, const uint8_t* program, uint8_t note, uint8_t velocity, uint8_t channel, Dx7TimbreState* ts) {
    state->noteObj.tuning_state_ = dx7Tuning;

    // Keep the previous pitch so the voice can glide to the new note.
    int32_t savedPortamento[6];
    bool glide = ts->controllers.portamento_enable_cc;
    if (glide) {
        state->noteObj.savePortamento(savedPortamento);
    }

    state->noteObj.init(program, note, velocity, channel, &ts->controllers);
    if (glide) {
        state->noteObj.restorePortamento(savedPortamento);
    }

    for (int i = 0; i < N; i++) {
        state->buffer[i] = 0;
    }
    state->bufferPos = N;
    state->active = true;
    state->released = false;
    state->note = note;
    state->velocity = velocity;
}

void dx7VoiceKeyUp(Dx7VoiceState* state) {
    if (state == nullptr || !state->active) {
        return;
    }
    state->noteObj.keyup();
    state->released = true;
}

bool isDx7VoiceActive(Dx7VoiceState* state) {
    return state != nullptr && state->active;
}

bool dx7VoiceRender(Dx7VoiceState* state, Dx7TimbreState* ts, float* out) {
    if (state == nullptr || !state->active) {
        return false;
    }

    if (state->bufferPos >= N) {
        for (int i = 0; i < N; i++) {
            state->buffer[i] = 0;
        }
        state->noteObj.compute(state->buffer, ts->lfoValue, ts->lfoDelay, &ts->controllers);
        state->bufferPos = 0;
    }

    for (int i = 0; i < BLOCK_SIZE; i++) {
        int32_t val = state->buffer[state->bufferPos + i] >> 4;
        int32_t clip = val < -(1 << 24) ? -32768 : (val >= (1 << 24) ? 32767 : (val >> 9));
        float f = (float)clip * (DX7_OUTPUT_GAIN / 32768.0f);
        *out++ = f;
        *out++ = f;
    }
    state->bufferPos += BLOCK_SIZE;

    if (!state->noteObj.isPlaying() || (state->released && state->noteObj.isFinished())) {
        state->active = false;
        return false;
    }
    return true;
}

void dx7VoiceUpdateProgram(Dx7VoiceState* state, const uint8_t* program) {
    if (state == nullptr || !state->active) {
        return;
    }
    state->noteObj.update(program, state->note, state->velocity, 1);
}

// preenFM3: fast live-parameter update. Dx7Note::update() is still used for
// note-on and full preset/engine/DX7 loads; this path avoids reloading all
// six operators when only one DX7 parameter changes.
void dx7VoiceUpdateParam(Dx7VoiceState* state, int paramId, int op) {
    if (state == nullptr || !state->active) {
        return;
    }
    if (paramId >= DX7_EG_RATE_1 && paramId <= DX7_DETUNE) {
        // Editor operator 0 is OP1; Dx7Note indexes patch blocks 0..5 with
        // 0 = OP6, so reverse the operator number.
        state->noteObj.updateOperator(5 - op, state->velocity);
    } else {
        state->noteObj.updateGlobal();
    }
}

void dx7VoiceUpdateProgramByte(Dx7VoiceState* state, int offset) {
    if (state == nullptr || !state->active) {
        return;
    }
    if (offset < 126) {
        // Program blocks are 0 = OP6 .. 5 = OP1.
        state->noteObj.updateOperator(offset / 21, state->velocity);
    } else {
        state->noteObj.updateGlobal();
    }
}

void dx7VoiceReset(Dx7VoiceState* state) {
    if (state == nullptr) {
        return;
    }
    state->active = false;
    state->released = false;
    state->bufferPos = N;
    state->note = 0;
    state->velocity = 0;
    for (int i = 0; i < N; i++) {
        state->buffer[i] = 0;
    }
}

void getDx7EnvelopeDisplay(const uint8_t* program, uint8_t operatorNumber, Dx7EnvelopeDisplay* env) {
    const uint8_t* op = program + (5 - operatorNumber) * 21;

    // A DX7 rate is the time needed to sweep the full level range. Using that
    // fixed range for every stage keeps the segment widths independent of the
    // levels, so editing a level only moves its own point.
    const float fullRange = (float)(Env::scaleoutlevel(99) >> 1) * (64.0f / 256.0f);

    for (int i = 0; i < 4; i++) {
        int qrate = (op[i] * 41) >> 6;
        if (qrate > 63) {
            qrate = 63;
        }
        int64_t inc = (int64_t)(4 + (qrate & 3)) << (2 + LG_N + (qrate >> 2));

        // inc is normalised to 44.1 kHz, so the sample count divided by
        // 44100 is the real duration at any sample rate.
        int64_t samples = (int64_t)(fullRange * 16777216.0f) / inc;
        env->time[i] = (float)samples / 44100.0f;
        env->level[i] = (float)op[4 + i] / 99.0f;
    }
}

/*
 * Decode a Yamaha SysEx message. The buffer holds the raw bytes with the
 * leading F0 removed, so it starts at the Yamaha ID (0x43) and includes the
 * trailing F7. Only the messages used by the DX7 voice/program editing path
 * are accepted; the 32-voice bulk dump is intentionally ignored.
 */
bool dx7ParseSysex(const uint8_t* data, uint16_t size, Dx7SysexMessage* out) {
    out->type = DX7_SYSEX_NONE;

    if (size < 3 || data[0] != 0x43) {
        return false;
    }

    const uint8_t subStatus = data[1] >> 4;
    const uint8_t channel = data[1] & 0x0F;

    if (subStatus == 0) {
        // Bulk data. Format 0 is a single voice: 43 ss fmt msb lsb <155> ck F7.
        if (data[2] != 0 || size < 162) {
            return false;
        }
        const uint8_t* voice = data + 5;
        int sum = 0;
        for (int i = 0; i < 155; i++) {
            sum += voice[i];
        }
        if (((-sum) & 0x7F) != voice[155]) {
            return false;
        }
        out->type = DX7_SYSEX_VOICE_DUMP;
        out->channel = channel;
        out->voiceData = voice;
        out->voiceSize = 155;
        return true;
    }

    if (subStatus == 1) {
        // Parameter change: 43 ss ggpp pppp dd [ck] F7. Some editors omit the
        // checksum, so only validate it when a checksum byte is present.
        if (size < 6) {
            return false;
        }
        const uint8_t group = data[2] >> 2;
        const uint16_t param = ((data[2] & 0x03) << 7) | data[3];
        const uint8_t value = data[4];
        if (data[5] != 0xF7) {
            const int sum = data[2] + data[3] + data[4];
            if (((-sum) & 0x7F) != data[5]) {
                return false;
            }
        }
        if (group == 0 && param < 156) {
            out->type = DX7_SYSEX_VOICE_PARAM;
            out->channel = channel;
            out->param = (uint8_t)param;
            out->value = value;
            return true;
        }
        if (group == 2 && param >= DX7_FUNC_MONO_POLY && param <= DX7_FUNC_AFTERTOUCH_ASSIGN) {
            out->type = DX7_SYSEX_FUNCTION_PARAM;
            out->channel = channel;
            out->param = (uint8_t)param;
            out->value = value;
            return true;
        }
    }

    return false;
}

void dx7EngineInit() {
    dx7Tuning = createStandardTuning();

    for (int i = 0; i < NUMBER_OF_TIMBRES; i++) {
        dx7TimbreInit(dx7TimbreStates + i);
    }
}
