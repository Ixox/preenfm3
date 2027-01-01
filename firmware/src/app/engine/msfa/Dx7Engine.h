/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

/*
 * DX7 engine state.
 *
 * Keep the vendored DX7 (Dexed/MSFA) headers out of the firmware headers and
 * expose an opaque state plus free functions instead, so those headers (and
 * their std dependencies) are not pulled into most translation units.
 *
 * The state of a voice is in the memory shared by the engines (VoiceMemory.h),
 * the one of a timbre in a RAM_D1 array.
 */

#ifndef DX7_ENGINE_H_
#define DX7_ENGINE_H_

#include "Common.h"

struct Dx7VoiceState;
struct Dx7TimbreState;

/*
 * Approximated operator envelope for the oscilloscope background.
 * time[] is in seconds, level[] is normalised to the highest stage (0..1).
 */
struct Dx7EnvelopeDisplay {
    float time[4];
    float level[4];
};

/*
 * DX7 "function parameters" (group 2). They are not part of the 156-byte voice
 * program and are only received through SysEx parameter changes.
 */
enum Dx7FunctionParam {
    DX7_FUNC_MONO_POLY = 64,
    DX7_FUNC_PITCH_BEND_RANGE,
    DX7_FUNC_PITCH_BEND_STEP,
    DX7_FUNC_PORTAMENTO_MODE,
    DX7_FUNC_PORTAMENTO_GLISS,
    DX7_FUNC_PORTAMENTO_TIME,
    DX7_FUNC_MOD_WHEEL_RANGE,
    DX7_FUNC_MOD_WHEEL_ASSIGN,
    DX7_FUNC_FOOT_RANGE,
    DX7_FUNC_FOOT_ASSIGN,
    DX7_FUNC_BREATH_RANGE,
    DX7_FUNC_BREATH_ASSIGN,
    DX7_FUNC_AFTERTOUCH_RANGE,
    DX7_FUNC_AFTERTOUCH_ASSIGN
};

enum Dx7SysexType { DX7_SYSEX_NONE = 0, DX7_SYSEX_VOICE_PARAM, DX7_SYSEX_FUNCTION_PARAM, DX7_SYSEX_VOICE_DUMP };

/*
 * Decoded DX7 SysEx message. `data` points into the raw buffer, which stays
 * valid until the next SysEx message.
 */
struct Dx7SysexMessage {
    uint8_t type;
    uint8_t channel;
    uint8_t param;
    uint8_t value;
    const uint8_t* voiceData;
    uint16_t voiceSize;
};

Dx7VoiceState* getDx7VoiceState(int index);
// When a voice is given to the engine, before any other access to its state.
void dx7VoiceBind(int index);
Dx7TimbreState* getDx7TimbreState(int index);

void dx7EngineInit();

// Decode a Yamaha SysEx message (raw bytes, leading F0 removed). Returns false
// for non-DX7 or unsupported (e.g. 32-voice bulk) messages.
bool dx7ParseSysex(const uint8_t* data, uint16_t size, Dx7SysexMessage* out);

void dx7TimbreInit(Dx7TimbreState* state);
void dx7TimbreKeyDown(Dx7TimbreState* state);
void dx7TimbreNextBlock(Dx7TimbreState* state);
void dx7TimbreLoadProgram(Dx7TimbreState* state, const uint8_t* program);
void dx7TimbreSetController(Dx7TimbreState* state, enum SourceEnum source, float value);
void dx7TimbreSetFunctionParam(Dx7TimbreState* state, uint8_t param, uint8_t value);
void dx7TimbreSetFootController(Dx7TimbreState* state, float value);
void dx7TimbreSetPortamentoEnable(Dx7TimbreState* state, bool enable);
bool dx7TimbreIsMono(Dx7TimbreState* state);

void dx7VoiceStart(Dx7VoiceState* state, const uint8_t* program, uint8_t note, uint8_t velocity, uint8_t channel, Dx7TimbreState* ts,
                   bool voiceStolen);
// Monophonic note start: keeps the portamento pitch of the previous note so
// the voice glides when portamento is enabled.
void dx7VoiceStartMono(Dx7VoiceState* state, const uint8_t* program, uint8_t note, uint8_t velocity, uint8_t channel, Dx7TimbreState* ts);
void dx7VoiceKeyUp(Dx7VoiceState* state);
bool isDx7VoiceActive(Dx7VoiceState* state);
bool dx7VoiceRender(Dx7VoiceState* state, Dx7TimbreState* ts, float* out);
void dx7VoiceUpdateProgram(Dx7VoiceState* state, const uint8_t* program);
void dx7VoiceUpdateParam(Dx7VoiceState* state, int paramId, int op);
// Update a single voice after one byte of the 156-byte program changed.
void dx7VoiceUpdateProgramByte(Dx7VoiceState* state, int offset);
void dx7VoiceReset(Dx7VoiceState* state);

void getDx7EnvelopeDisplay(const uint8_t* program, uint8_t operatorNumber, Dx7EnvelopeDisplay* env);

#endif
