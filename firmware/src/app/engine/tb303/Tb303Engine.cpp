/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "Tb303Engine.h"

#include <math.h>
#include <new>
#include <string.h>

#include "PersistenceMagic.h"
#include "RandomTools.h"
#include "SynthState.h"
#include "Timbre.h"
#include "Voice.h"
#include "engine/common/EnginePlaces.h"

static Tb303Synth tb303Synths_[TB303_SYNTHS] __attribute__((section(".ram_d1")));
static EnginePlaces<Tb303Engine, TB303_SYNTHS> tb303Places_;

// MIDI CC map (GM2/MPE conventions, same as the schwung-303 plugin).
enum Tb303ControlChange {
    TB303_CC_VOLUME = 7,
    TB303_CC_DRIVE = 12,
    TB303_CC_DRIVE_MIX = 13,
    TB303_CC_ACCENT = 16,
    TB303_CC_ENV_MOD = 70,
    TB303_CC_RESONANCE = 71,
    TB303_CC_CUTOFF = 74,
    TB303_CC_DECAY = 75,
};

static float clamp01(float v) {
    if (v < 0.0f) {
        return 0.0f;
    }
    if (v > 1.0f) {
        return 1.0f;
    }
    return v;
}

Tb303Engine::Tb303Engine()
    : timbre_(nullptr), synthState_(nullptr), timbreNumber_(0), synth_(nullptr), carrier_(nullptr), decayMin_(200.0), decayMax_(2000.0) {
    memset(&params_, 0, sizeof(params_));
}

void Tb303Engine::init(Timbre* timbre, SynthState* synthState) {
    timbre_ = timbre;
    synthState_ = synthState;
    timbreNumber_ = timbre->getTimbreNumber();
    carrier_ = nullptr;

    synth_ = nullptr;
    tb303Places_.release(this);
    initNewPreset();
}

bool Tb303Engine::isSelected() const {
    return synthState_->mixerState_.instrumentState_[timbreNumber_].engine == SYNTH_ENGINE_TB303;
}

void Tb303Engine::placeLost() {
    synth_ = nullptr;
    __DMB();
}

// Without a free synth, the instrument is silent.
void Tb303Engine::takeSynth() {
    if (timbre_->getEngine() != SYNTH_ENGINE_TB303) {
        return;
    }
    bool isNew;
    const int place = tb303Places_.take(this, isNew);
    if (!isNew) {
        return;
    }
    Tb303Synth* synth = new (&tb303Synths_[place]) Tb303Synth();
    synth->engine.setSampleRate(PREENFM_FREQUENCY);
    synth->drive.prepare((double)PREENFM_FREQUENCY);
    __DMB();
    synth_ = synth;
}

void Tb303Engine::initNewPreset() {
    params_.cutoff = 0.5f;
    params_.resonance = 0.5f;
    params_.envMod = 0.5f;
    params_.decay = 0.5f;
    params_.accent = 0.5f;
    params_.volume = 1.0f;
    params_.waveform = 0.0f;
    params_.tuning = 0.5f;
    params_.devil = 0.0f;
    params_.normalDecay = 0.5f;
    params_.accentDecay = 0.5f;
    params_.feedbackHpf = 0.5f;
    params_.softAttack = 0.0f;
    params_.slideTime = 0.3f;
    params_.driveModel = 0.0f;
    params_.drive = 0.0f;
    params_.driveMix = 1.0f;
    params_.oversampling = 0.0f; // Off
    afterNewParamsLoad();
}

const char* const* Tb303Engine::getRandomizerNames() const {
    static const char* const names[] = {"Wave", "Decay", "Filter", "Accent"};
    return names;
}

// The tuning, the volume and the oversampling do not change.
void Tb303Engine::randomizePreset(int operatorRandom, int envelopeTypeRandom, int imRandom, int modulationRandom) {
    if (operatorRandom > 0) {
        params_.waveform = (float)getRandomInt(2);
        params_.driveModel = operatorRandom == 1 ? 0.0f : (float)getRandomInt(2);
        params_.drive = getRandomFloat(0.2f * (operatorRandom - 1), 0.3f * operatorRandom);
        params_.driveMix = getRandomFloat(0.5f, 1.0f);
    }

    // The normal and accent decays and the attack are only heard with Devilfish.
    switch (envelopeTypeRandom) {
    case 1:
        params_.decay = getRandomFloat(0.0f, 0.35f);
        params_.normalDecay = getRandomFloat(0.1f, 0.4f);
        params_.accentDecay = getRandomFloat(0.0f, 0.3f);
        params_.softAttack = 0.0f;
        break;
    case 2:
        params_.decay = getRandomFloat(0.6f, 1.0f);
        params_.normalDecay = getRandomFloat(0.6f, 1.0f);
        params_.accentDecay = getRandomFloat(0.4f, 1.0f);
        params_.softAttack = getRandomFloat(0.3f, 0.6f);
        break;
    case 3:
        params_.decay = getRandomFloat(0.0f, 1.0f);
        params_.normalDecay = getRandomFloat(0.1f, 1.0f);
        params_.accentDecay = getRandomFloat(0.0f, 1.0f);
        params_.softAttack = getRandomFloat(0.0f, 0.6f);
        break;
    }

    if (imRandom > 0) {
        params_.cutoff = getRandomFloat(0.4f - 0.1f * imRandom, 0.5f + 0.15f * imRandom);
        params_.resonance = getRandomFloat(0.2f * imRandom, 0.4f + 0.2f * imRandom);
        params_.envMod = getRandomFloat(0.15f * imRandom, 0.4f + 0.2f * imRandom);
        params_.feedbackHpf = imRandom == 3 ? getRandomFloat(0.0f, 1.0f) : 0.5f;
    }

    if (modulationRandom > 0) {
        params_.accent = getRandomFloat(0.25f * (modulationRandom - 1), 0.4f + 0.2f * modulationRandom);
        params_.slideTime = getRandomFloat(0.1f, 0.25f * modulationRandom);
        params_.devil = modulationRandom == 3 || (modulationRandom == 2 && getRandomInt(2) == 0) ? 1.0f : 0.0f;
    }

    applyAllParams();
}

void Tb303Engine::afterNewParamsLoad() {
    takeSynth();
    applyAllParams();
}

void Tb303Engine::applyDevilMods() {
    if (params_.devil >= 0.5f) {
        decayMin_ = 30.0;
        decayMax_ = 3000.0;
        synth_->engine.setAmpDecay(linToLin(params_.normalDecay, 0.0, 1.0, 30.0, 3000.0));
        synth_->engine.setAccentDecay(linToLin(params_.accentDecay, 0.0, 1.0, 30.0, 3000.0));
        synth_->engine.setFeedbackHighpass(linToExp(params_.feedbackHpf, 0.0, 1.0, 350.0, 100.0));
        synth_->engine.setNormalAttack(linToExp(params_.softAttack, 0.0, 1.0, 0.3, 3000.0));
        synth_->engine.setSlideTime(linToLin(params_.slideTime, 0.0, 1.0, 2.0, 360.0));
    } else {
        decayMin_ = 200.0;
        decayMax_ = 2000.0;
        synth_->engine.setAmpDecay(1230.0);
        synth_->engine.setAccentDecay(200.0);
        synth_->engine.setFeedbackHighpass(150.0);
        synth_->engine.setNormalAttack(3.0);
        synth_->engine.setSlideTime(60.0);
    }
    // Decay range may have changed.
    synth_->engine.setDecay(linToExp(params_.decay, 0.0, 1.0, decayMin_, decayMax_));
}

void Tb303Engine::applyParam(int paramId) {
    if (synth_ == nullptr) {
        return;
    }
    switch (paramId) {
    case TB303_CUTOFF:
        synth_->engine.setCutoff(linToExp(clamp01(params_.cutoff), 0.0, 1.0, 314.0, 2394.0));
        break;
    case TB303_RESONANCE:
        synth_->engine.setResonance(linToLin(clamp01(params_.resonance), 0.0, 1.0, 0.0, 100.0));
        break;
    case TB303_ENV_MOD:
        synth_->engine.setEnvMod(linToLin(clamp01(params_.envMod), 0.0, 1.0, 0.0, 100.0));
        break;
    case TB303_DECAY:
        synth_->engine.setDecay(linToExp(clamp01(params_.decay), 0.0, 1.0, decayMin_, decayMax_));
        break;
    case TB303_ACCENT:
        synth_->engine.setAccent(linToLin(clamp01(params_.accent), 0.0, 1.0, 0.0, 100.0));
        break;
    case TB303_VOLUME:
        synth_->engine.setVolume(linToLin(clamp01(params_.volume), 0.0, 1.0, -60.0, 0.0));
        break;
    case TB303_WAVEFORM:
        synth_->engine.setWaveform(params_.waveform >= 0.5f ? 1.0 : 0.0);
        break;
    case TB303_TUNING:
        synth_->engine.setTuning(linToLin(clamp01(params_.tuning), 0.0, 1.0, 400.0, 480.0));
        break;
    case TB303_DEVIL:
    case TB303_NORMAL_DECAY:
    case TB303_ACCENT_DECAY:
    case TB303_FEEDBACK_HPF:
    case TB303_SOFT_ATTACK:
    case TB303_SLIDE_TIME:
        applyDevilMods();
        break;
    case TB303_DRIVE_MODEL:
        synth_->drive.set_model(params_.driveModel >= 0.5f ? 1 : 0);
        break;
    case TB303_DRIVE:
    case TB303_DRIVE_MIX:
        // Read at render time.
        break;
    case TB303_OVERSAMPLING:
        synth_->engine.setOversampling(params_.oversampling < 0.5f ? 1 : (params_.oversampling < 1.5f ? 2 : 4));
        break;
    default:
        break;
    }
}

void Tb303Engine::applyAllParams() {
    for (int id = 0; id < TB303_PARAM_COUNT; id++) {
        applyParam(id);
    }
}

void Tb303Engine::bindVoice(Voice* voice) {
    carrier_ = voice;
    voice->bindTimbre(timbre_);
    voice->playing_ = false;
    voice->released_ = false;
}

void Tb303Engine::noteOn(char note, char velocity) {
    if (timbre_->maxVoices_ == 0 || synth_ == nullptr) {
        return;
    }
    const int voiceIndex = timbre_->allocateVoice(note & 0x7f);
    if (voiceIndex == -1) {
        return;
    }
    carrier_ = timbre_->voices_[voiceIndex];
    carrier_->note_ = (char)(note & 0x7f);
    carrier_->startFxGain();
    carrier_->playing_ = true;
    carrier_->released_ = false;

    synth_->engine.noteOn(note & 0x7f, velocity & 0x7f, 0.0);

    if ((note & 0x7f) <= timbre_->lowerNote_ || timbre_->lowerNoteReleased_) {
        timbre_->lowerNote_ = note & 0x7f;
        timbre_->lowerNoteReleased_ = false;
        timbre_->lowerNoteFrequency_ = diatonicScaleFrequency[note & 0x7f];
    }
}

void Tb303Engine::noteOff(char note) {
    if ((note & 0x7f) == timbre_->lowerNote_) {
        timbre_->lowerNoteReleased_ = true;
    }

    if (synth_ != nullptr) {
        synth_->engine.noteOn(note & 0x7f, 0, 0.0);
    }
}

void Tb303Engine::killVoice(Voice* voice) {
    if (voice == carrier_) {
        if (synth_ != nullptr) {
            synth_->engine.allNotesOff();
        }
        carrier_ = nullptr;
    }
    voice->playing_ = false;
    voice->released_ = false;
    // Not rendered anymore: the last block would be replayed forever.
    voice->emptyBuffer();
}

void Tb303Engine::noteOffVoice(Voice* voice) {
    if (voice == carrier_ && synth_ != nullptr) {
        synth_->engine.allNotesOff();
        voice->released_ = true;
    }
}

void Tb303Engine::noteOffVoiceQuick(Voice* voice) {
    noteOffVoice(voice);
}

uint8_t Tb303Engine::voicesNextBlock() {
    if (synth_ == nullptr || carrier_ == nullptr || !carrier_->isPlaying()) {
        return 0;
    }

    float buf[BLOCK_SIZE];
    for (int i = 0; i < BLOCK_SIZE; i++) {
        buf[i] = (float)synth_->engine.getSample();
    }

    if (params_.drive > 0.0f && params_.driveMix > 0.0f) {
        synth_->drive.process(buf, BLOCK_SIZE, params_.drive, params_.driveMix);
    }

    float* out = carrier_->getSampleBlock();
    for (int i = 0; i < BLOCK_SIZE; i++) {
        *out++ = buf[i];
        *out++ = buf[i];
    }

    carrier_->isFullOfZero_ = false;
    carrier_->fxAfterBlock(0.0f, 0.0f, 0.0f);

    // The drive rings long after the oscillator has stopped: cutting it there clicks.
    bool silent = synth_->engine.isIdle();
    for (int i = 0; silent && i < BLOCK_SIZE; i++) {
        silent = fabsf(buf[i]) < 0.0001f;
    }

    if (silent) {
        carrier_->playing_ = false;
        carrier_->released_ = false;
        carrier_->emptyBuffer();
        return 0;
    }
    return 1;
}

void Tb303Engine::noteOnMpe(uint8_t channel, uint8_t note, uint8_t velocity) {
    (void)channel;
    noteOn((char)note, (char)velocity);
}

void Tb303Engine::noteOffMpe(uint8_t channel, uint8_t note, uint8_t velocity) {
    (void)channel;
    (void)velocity;
    noteOff((char)note);
}

void Tb303Engine::engineParamChanged(int paramId, int context, float oldValue, float newValue) {
    (void)context;
    (void)oldValue;
    if (paramId < 0 || paramId >= TB303_PARAM_COUNT) {
        return;
    }
    tb303SetParamValue(&params_, paramId, newValue);
    applyParam(paramId);
}

uint8_t* Tb303Engine::getPatchMemory() {
    return (uint8_t*)&params_;
}

void Tb303Engine::patchMemoryChanged() {
    applyAllParams();
}

bool Tb303Engine::midiData(int timbre, const MidiData& data) {
    (void)timbre;
    if (data.type != MIDI_DATA_CC) {
        return false;
    }

    int paramId;
    switch (data.cc) {
    case TB303_CC_CUTOFF:
        paramId = TB303_CUTOFF;
        break;
    case TB303_CC_RESONANCE:
        paramId = TB303_RESONANCE;
        break;
    case TB303_CC_DECAY:
        paramId = TB303_DECAY;
        break;
    case TB303_CC_ENV_MOD:
        paramId = TB303_ENV_MOD;
        break;
    case TB303_CC_ACCENT:
        paramId = TB303_ACCENT;
        break;
    case TB303_CC_VOLUME:
        paramId = TB303_VOLUME;
        break;
    case TB303_CC_DRIVE:
        paramId = TB303_DRIVE;
        break;
    case TB303_CC_DRIVE_MIX:
        paramId = TB303_DRIVE_MIX;
        break;
    default:
        return false;
    }

    const float newValue = (float)data.ccValue * (1.0f / 127.0f);
    const float oldValue = tb303ParamValue(&params_, paramId);
    if (oldValue != newValue) {
        synthState_->propagateNewEngineParamValueFromExternal(timbreNumber_, paramId, 0, oldValue, newValue);
    }
    return true;
}

bool Tb303Engine::midiParamFeedback(int paramId, int context, float newValue, struct MidiParamMessage& out) const {
    (void)context;
    int cc;
    switch (paramId) {
    case TB303_CUTOFF:
        cc = TB303_CC_CUTOFF;
        break;
    case TB303_RESONANCE:
        cc = TB303_CC_RESONANCE;
        break;
    case TB303_DECAY:
        cc = TB303_CC_DECAY;
        break;
    case TB303_ENV_MOD:
        cc = TB303_CC_ENV_MOD;
        break;
    case TB303_ACCENT:
        cc = TB303_CC_ACCENT;
        break;
    case TB303_VOLUME:
        cc = TB303_CC_VOLUME;
        break;
    case TB303_DRIVE:
        cc = TB303_CC_DRIVE;
        break;
    case TB303_DRIVE_MIX:
        cc = TB303_CC_DRIVE_MIX;
        break;
    default:
        return false;
    }

    int ccValue = (int)(newValue * 127.0f + 0.5f);
    if (ccValue < 0) {
        ccValue = 0;
    } else if (ccValue > 127) {
        ccValue = 127;
    }

    out.isNrpn = false;
    out.cc = (uint8_t)cc;
    out.ccValue = (uint8_t)ccValue;
    return true;
}

uint32_t Tb303Engine::getStorageMagic() const {
    return TB303_PRESET_MAGIC;
}

int Tb303Engine::getStorageNameOffset(uint32_t magic) const {
    return magic == TB303_PRESET_MAGIC ? (int)sizeof(Tb303Params) : -1;
}

const char* Tb303Engine::getStorageDefaultName() const {
    return "303";
}

uint32_t Tb303Engine::getStorageBlob(uint8_t* out, uint32_t maxSize, const TimbreSharedParams& shared) {
    const uint32_t nameOffset = sizeof(Tb303Params);
    const uint32_t sharedOffset = nameOffset + 16;
    if (maxSize < sharedOffset + sizeof(TimbreSharedParams)) {
        return 0;
    }
    memcpy(out, &params_, sizeof(Tb303Params));
    memcpy(out + nameOffset, shared.presetName, 13);
    memcpy(out + sharedOffset, &shared, sizeof(TimbreSharedParams));
    return sharedOffset + sizeof(TimbreSharedParams);
}

bool Tb303Engine::loadStorageBlob(const uint8_t* in, uint32_t size, uint32_t magic) {
    if (magic != TB303_PRESET_MAGIC) {
        return false;
    }

    const uint32_t nameOffset = sizeof(Tb303Params);
    const uint32_t sharedOffset = nameOffset + 16;
    if (size < sharedOffset + sizeof(TimbreSharedParams)) {
        return false;
    }

    memcpy(&params_, in, sizeof(Tb303Params));

    TimbreSharedParams shared;
    memcpy(&shared, in + sharedOffset, sizeof(shared));
    timbre_->setSharedParams(shared);
    afterNewParamsLoad();
    return true;
}
