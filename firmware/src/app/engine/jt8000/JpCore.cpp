/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "JpCore.h"

#include <string.h>

#include "core/JpMap.h"
#include "core/dsp/Curves.h"
#include "gen/ParamTable.h"

// The delay lines are int16 and live in RAM_D2, not with the rest of the engine
// in RAM_D1: RAM_D2 is the only region with 122 K contiguous left.
static int16_t jpDelayPool[JT::FxChain::kDelaySamples] __attribute__((section(".ram_d2")));
// Echo lines of the Feedback oscillators, 32 K in RAM_D1.
static int16_t jfbkPool[JT::SynthCore::kJfbkPoolSamples] __attribute__((section(".ram_d1")));

JpCore::JpCore() : core_(store_, combPool_, fxPool_), boundTimbre_(-1) {
    // The delay lines are a separate int16 buffer, attached after SynthCore has
    // built its chain (see init()).
}

void JpCore::init() {
    memset(combPool_, 0, sizeof(combPool_));
    memset(fxPool_, 0, sizeof(fxPool_));
    memset(jpDelayPool, 0, sizeof(jpDelayPool));
    core_.attachDelayLines(jpDelayPool, JT::FxChain::kDelayLen);
    core_.attachJfbkLines(jfbkPool);
    core_.allSoundOff();
    boundTimbre_ = -1;
}

void JpCore::bind(int timbre) {
    if (boundTimbre_ != timbre) {
        core_.allSoundOff();
        boundTimbre_ = timbre;
    }
}

void JpCore::setParam(int index, float norm) {
    if (index < 0 || index >= JP8000_PARAM_COUNT) {
        return;
    }
    const float clamped = norm < 0.0f ? 0.0f : (norm > 1.0f ? 1.0f : norm);
    store_.set(kJp8000ParamIds[index], clamped, JT::Origin::Ui);
}

float JpCore::paramValue(int index) const {
    if (index < 0 || index >= JP8000_PARAM_COUNT) {
        return 0.0f;
    }
    return store_.get(kJp8000ParamIds[index]);
}

void JpCore::resetParams() {
    for (int i = 0; i < JP8000_PARAM_COUNT; i++) {
        const JT::Params::ParamDesc* d = JT::Params::find(kJp8000ParamIds[i]);
        if (d != nullptr) {
            store_.set(kJp8000ParamIds[i], JT::Curves::toNorm(*d, d->def), JT::Origin::Init);
        }
    }
}

void JpCore::noteOn(int note, int velocity) {
    // Parameter changes first: SynthCore drains notes before parameters, so a
    // note queued in the same block as a poly-mode change would be played with
    // the old mode and then killed by the change.
    core_.drainParams();
    core_.noteOn((uint8_t)(note & 0x7f), (uint8_t)(velocity & 0x7f));
}

void JpCore::noteOff(int note) {
    core_.noteOff((uint8_t)(note & 0x7f));
}

void JpCore::modWheel(uint8_t value7) {
    core_.modWheel((uint8_t)(value7 & 0x7f));
}

void JpCore::pitchBend(uint16_t value14) {
    core_.pitchBend(value14);
}

void JpCore::killAll() {
    core_.allSoundOff();
}

bool JpCore::anyVoiceActive() const {
    return core_.activeVoices() != 0;
}

int JpCore::activeVoices() const {
    return (int)core_.activeVoices();
}

void JpCore::clearDelayLine() {
    core_.clearDelayLine();
}

bool JpCore::importJpPatch(const uint8_t* patch248, int layer) {
    if (patch248 == nullptr) {
        return false;
    }
    store_.beginBulk();
    JT::JpMap::applyPatch(store_, patch248, (uint8_t)(layer & 1), JT::Origin::SysEx);
    store_.endBulk();
    return true;
}

void JpCore::setExternalBpm(float bpm) {
    core_.setExternalBpm(bpm);
}

void JpCore::transportStart() {
    core_.transportStart();
}

void JpCore::transportStop() {
    core_.transportStop();
}

void JpCore::transportContinue() {
    core_.transportContinue();
}

void JpCore::renderBlock(float* interleaved) {
    float left[BLOCK_SIZE];
    float right[BLOCK_SIZE];
    core_.renderBlock(left, right, BLOCK_SIZE);
    for (int i = 0; i < BLOCK_SIZE; i++) {
        *interleaved++ = left[i];
        *interleaved++ = right[i];
    }
}
