/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "Jp8000Engine.h"

#include <string.h>

#include "Jp8000Sysex.h"
#include "JpCore.h"
#include "MidiControlChange.h"
#include "SynthState.h"
#include "Timbre.h"
#include "Voice.h"

namespace {
// Blob layout: a header, the patch, the 12-byte name, the shared timbre state.
// The header is what makes a preset written by an older build recognisable:
// without it a patch from a build with a different parameter count loads
// shifted by a few bytes and plays silence.
struct Jp8000BlobHeader {
    uint16_t version;
    uint16_t paramCount;
};
// v2: 187 parameters (v1 was 114, before the delay, velocity and
// arpeggiator joined the table). The header check below makes a preset from
// another build a clean refusal rather than a patch shifted by a few bytes.
constexpr uint16_t JP8000_BLOB_VERSION = 2;
constexpr uint32_t JP8000_NAME_LEN = 16;
} // namespace

// The engine's runtime for the whole firmware, off DTCMRAM (which is tight).
static JpCore jpCore __attribute__((section(".ram_d1")));

// The preset slot is 1024 bytes with a 5-byte magic: patch, name and the
// shared timbre state must fit in what is left.
static_assert(sizeof(Jp8000Params) + 16 + sizeof(TimbreSharedParams) <= 1024 - 5,
              "JT8000 storage blob exceeds the preset payload");

Jp8000Engine::Jp8000Engine() : timbre_(nullptr), synthState_(nullptr), timbreNumber_(0) {
    params_ = JP8000_DEFAULT_PARAMS;
}

// A byte has no exact middle: 128 is the stored centre and must read as 0.5,
// or settings like detune and fine tune are slightly off.
static inline float byteToNorm(int byte) {
    return byte == 128 ? 0.5f : (float)byte * (1.0f / 255.0f);
}

void Jp8000Engine::init(Timbre* timbre, SynthState* synthState) {
    timbre_ = timbre;
    synthState_ = synthState;
    timbreNumber_ = timbre->getTimbreNumber();
    jpCore.init();
    initNewPreset();

    // The factory patch carries a name, so a fresh timbre is not anonymous.
    if (timbre_->sharedParams().presetName[0] == 0) {
        timbre_->setPresetName(JP8000_DEFAULT_NAME);
    }
}

void Jp8000Engine::initNewPreset() {
    params_ = JP8000_DEFAULT_PARAMS;
    afterNewParamsLoad();
}

void Jp8000Engine::afterNewParamsLoad() {
    applyParams();
}

void Jp8000Engine::applyParams() {
    if (!ownsCore()) {
        return;
    }
    for (int i = 0; i < JP8000_PARAM_COUNT; i++) {
        jpCore.setParam(i, byteToNorm(params_.value[i]));
    }
}

bool Jp8000Engine::ownsCore() const {
    return jpCore.boundTimbre() == timbreNumber_;
}

bool Jp8000Engine::isOurs(Voice* voice) const {
    return voice != nullptr && voice->getCurrentTimbre() == timbre_;
}

Voice* Jp8000Engine::claimVoice(int note) {
    const int index = timbre_->allocateVoice(note);
    if (index < 0) {
        return nullptr;
    }
    Voice* voice = timbre_->voices_[index];
    voice->note_ = (char)note;
    voice->playing_ = true;
    voice->released_ = false;
    return voice;
}

uint8_t Jp8000Engine::getMaxVoices() const {
    // SynthCore has VoiceAllocator::kMaxVoices voices of its own; this is how
    // many preenFM3 voices are claimed to mirror them (the mixer's count).
    return JT::VoiceAllocator::kMaxVoices;
}

uint8_t Jp8000Engine::getPlayMode() const {
    // The mixer only flags a non-poly timbre. The engine's voices are summed by
    // Timbre like any other engine, so isUnisonMode() stays false.
    return PLAY_MODE_POLY;
}

void Jp8000Engine::bindVoice(Voice* voice) {
    voice->bindTimbre(timbre_);
}

void Jp8000Engine::noteOn(char note, char velocity) {
    if (timbre_ == nullptr || timbre_->getMaxVoices() == 0) {
        return;
    }

    // Only one timbre drives the core; taking it over silences what was there.
    if (!ownsCore()) {
        jpCore.bind(timbreNumber_);
        applyParams();
    }

    // A kill not rendered yet (preset load) must reach the core before the note.
    if (killedCount_ > 0) {
        if (killedCount_ >= (int)timbre_->numberOfVoices_) {
            jpCore.killAll();
        }
        killedCount_ = 0;
    }

    // preenFM3's voice is a ledger entry: it gives the mixer an honest count and
    // lets Timbre steal. The audio comes from SynthCore, which allocates its own
    // voices internally (poly, mono, unison and legato all live there).
    if (claimVoice(note & 0x7f) == nullptr) {
        return;
    }
    jpCore.noteOn(note & 0x7f, velocity & 0x7f);
    awake_ = true;

    if (note <= timbre_->lowerNote_ || timbre_->lowerNoteReleased_) {
        timbre_->lowerNote_ = note;
        timbre_->lowerNoteReleased_ = false;
        timbre_->lowerNoteFrequency_ = diatonicScaleFrequency[(int)note];
    }
}

void Jp8000Engine::noteOff(char note) {
    if (timbre_ == nullptr || !ownsCore()) {
        return;
    }
    if (note == timbre_->lowerNote_) {
        timbre_->lowerNoteReleased_ = true;
    }

    const int count = (int)timbre_->numberOfVoices_;
    for (int k = 0; k < count; k++) {
        Voice* voice = timbre_->voices_[timbre_->voiceNumber_[k]];
        if (voice->note_ == note && voice->playing_ && !voice->released_) {
            voice->released_ = true;
        }
    }
    jpCore.noteOff(note & 0x7f);
}

void Jp8000Engine::killVoice(Voice* voice) {
    // SynthCore owns the audio voices; a preenFM3 voice going away only means
    // its note has to stop there too.
    if (voice->playing_ && !voice->released_) {
        jpCore.noteOff(voice->note_ & 0x7f);
    }
    if (voice->playing_ || awake_) {
        killedCount_++;
    }
    voice->playing_ = false;
    voice->released_ = false;
}

void Jp8000Engine::noteOffVoice(Voice* voice) {
    if (voice->playing_ && !voice->released_) {
        voice->released_ = true;
        jpCore.noteOff(voice->note_ & 0x7f);
    }
}

void Jp8000Engine::noteOffVoiceQuick(Voice* voice) {
    killVoice(voice);
}

uint8_t Jp8000Engine::voicesNextBlock() {
    if (timbre_ == nullptr || !ownsCore()) {
        return 0;
    }

    const int count = (int)timbre_->numberOfVoices_;

    // All of them killed (not one stolen): silence the core too.
    if (killedCount_ > 0) {
        if (killedCount_ >= count) {
            jpCore.killAll();
        }
        killedCount_ = 0;
    }

    // SynthCore renders ONE bus for all its voices, so the first of preenFM3's
    // voices carries it, playing or not, and the rest stay empty.
    if (awake_ && count > 0) {
        Voice* carrier = timbre_->voices_[timbre_->voiceNumber_[0]];
        carrier->isFullOfZero_ = false;
        jpCore.renderBlock(carrier->getSampleBlock());
        if (jpCore.isIdle()) {
            awake_ = false;
            carrier->emptyBuffer();
        }
    }

    const bool coreDone = !jpCore.anyVoiceActive();
    for (int k = 0; k < count; k++) {
        Voice* voice = timbre_->voices_[timbre_->voiceNumber_[k]];
        if (k > 0 || !awake_) {
            voice->emptyBuffer();
        }
        // The core does not say which voice plays which note: the released ones
        // end together with its last voice.
        if (coreDone && voice->released_) {
            voice->playing_ = false;
            voice->released_ = false;
        }
    }

    return (uint8_t)jpCore.activeVoices();
}

namespace {

// Compact index of a JT ParamID, or -1. The table is 114 entries: a linear
// scan is fine at MIDI rate and keeps the mapping generated, not hand-kept.
int indexOfId(uint16_t id) {
    for (int i = 0; i < JP8000_PARAM_COUNT; i++) {
        if (kJp8000ParamIds[i] == id) {
            return i;
        }
    }
    return -1;
}

// Compact index of the parameter bound to a curated CC, or -1.
int indexOfCc(uint8_t cc) {
    for (int i = 0; i < JP8000_PARAM_COUNT; i++) {
        const JT::Params::ParamDesc* d = JT::Params::find(kJp8000ParamIds[i]);
        if (d != nullptr && d->cc == (int16_t)cc) {
            return i;
        }
    }
    return -1;
}

} // namespace

// Called from the main loop (MidiDecoder::processAsyncActions), not the audio
// ISR: JpMap::applyPatch writes the parameter store some two hundred times,
// which is control-plane work by ParameterStore's own contract.
void Jp8000Engine::handleSysex(const uint8_t* data, uint16_t size) {
    Jp8000Sysex::Patch patch;
    if (!Jp8000Sysex::parse(data, size, &patch) || timbre_ == nullptr) {
        return;
    }

    // Only one timbre drives the core, and the converter writes through the
    // store, so an import has to own it first or it would overwrite another
    // timbre's sound. Same takeover a note does.
    if (!ownsCore()) {
        jpCore.bind(timbreNumber_);
        applyParams();
    }
    if (!jpCore.importJpPatch(patch.data, 0)) {
        return;
    }
    jpCore.clearDelayLine();
    syncParamsFromStore();

    char presetName[17];
    if (Jp8000Sysex::name(patch, presetName) > 0) {
        timbre_->setPresetName(presetName);
    }
}

// The converter writes the store; the blob the editor edits and the storage
// layer saves is params_. Reading it back keeps the two in step. One byte of
// rounding, the same loss the UI has always had.
void Jp8000Engine::syncParamsFromStore() {
    for (int i = 0; i < JP8000_PARAM_COUNT; i++) {
        float v = jpCore.paramValue(i) * 255.0f + 0.5f;
        if (v < 0.0f) {
            v = 0.0f;
        } else if (v > 255.0f) {
            v = 255.0f;
        }
        params_.value[i] = (uint8_t)v;
    }
}

bool Jp8000Engine::midiData(int timbre, const struct MidiData& data) {
    (void)timbre;
    if (!ownsCore()) {
        return false;
    }

    if (data.type == MIDI_DATA_PITCHBEND) {
        // The JP-8000's bend reaches every voice through SynthCore, which
        // applies the patch's own up/down ranges (voice.bend_range).
        jpCore.pitchBend(data.nrpnValue);
        return true;
    }
    if (data.type == MIDI_DATA_CC &&
        (data.cc == CC_MODWHEEL || data.cc == CC_BREATH || data.cc == CC_FOOT)) {
        // The wheel is LFO2's master depth VCA on the JP-8000 (gated by the
        // patch's MOD WHL switch); breath and foot drive the same amount so a
        // wind or pedal controller can open it too.
        jpCore.modWheel(data.ccValue);
        return true;
    }

    // Curated CCs and NRPN, both straight from the generated table: a
    // parameter's ParamID is also its NRPN number upstream.
    int index = -1;
    float norm = 0.0f;
    if (data.type == MIDI_DATA_CC) {
        index = indexOfCc(data.cc);
        norm = (float)data.ccValue * (1.0f / 127.0f);
    } else if (data.type == MIDI_DATA_NRPN) {
        index = indexOfId(data.nrpnParam);
        norm = (float)data.nrpnValue * (1.0f / 16383.0f);
    }
    if (index < 0) {
        return false;
    }

    const float oldValue = byteToNorm(params_.value[index]);
    const int byte = (int)(norm * 255.0f + 0.5f);
    const float newValue = byteToNorm(byte);
    if (newValue == oldValue) {
        return true;
    }
    // External: applies the change and refreshes the UI, without echoing it
    // back to the controller.
    synthState_->propagateNewEngineParamValueFromExternal(timbreNumber_, index, 0, oldValue, newValue);
    return true;
}

bool Jp8000Engine::midiParamFeedback(int paramId, int context, float newValue, struct MidiParamMessage& out) const {
    (void)context;
    if (paramId < 0 || paramId >= JP8000_PARAM_COUNT) {
        return false;
    }
    const JT::Params::ParamDesc* d = JT::Params::find(kJp8000ParamIds[paramId]);
    if (d == nullptr) {
        return false;
    }

    const float norm = newValue < 0.0f ? 0.0f : (newValue > 1.0f ? 1.0f : newValue);
    if (d->cc >= 0) {
        out.isNrpn = false;
        out.cc = (uint8_t)d->cc;
        out.ccValue = (uint8_t)(norm * 127.0f + 0.5f);
        return true;
    }
    out.isNrpn = true;
    out.nrpn = kJp8000ParamIds[paramId];
    out.nrpnValue = (uint16_t)(norm * 16383.0f + 0.5f);
    return true;
}

bool Jp8000Engine::midiPatchParam(int timbre, int index, struct MidiParamMessage& out) const {
    (void)timbre;
    if (index < 0 || index >= JP8000_PARAM_COUNT) {
        return false;
    }
    out.isNrpn = true;
    out.nrpn = kJp8000ParamIds[index];
    out.nrpnValue = (uint16_t)((float)params_.value[index] * (16383.0f / 255.0f) + 0.5f);
    return true;
}

void Jp8000Engine::noteOnMpe(uint8_t channel, uint8_t note, uint8_t velocity) {
    (void)channel;
    noteOn((char)note, (char)velocity);
}

void Jp8000Engine::noteOffMpe(uint8_t channel, uint8_t note, uint8_t velocity) {
    (void)channel;
    (void)velocity;
    noteOff((char)note);
}

void Jp8000Engine::engineParamChanged(int paramId, int context, float oldValue, float newValue) {
    (void)oldValue;
    if (context != 0 || paramId < 0 || paramId >= JP8000_PARAM_COUNT) {
        return;
    }

    float norm = newValue;
    if (norm < 0.0f) {
        norm = 0.0f;
    } else if (norm > 1.0f) {
        norm = 1.0f;
    }
    params_.value[paramId] = (uint8_t)(norm * 255.0f + 0.5f);
    if (ownsCore()) {
        jpCore.setParam(paramId, byteToNorm(params_.value[paramId]));
        // Asleep, the delay cannot glide to its new time: the next note would
        // play the glide, and bend.
        if (paramId == JP8000_P100 && !awake_) {
            jpCore.clearDelayLine();
        }
    }
}

uint8_t* Jp8000Engine::getPatchMemory() {
    return (uint8_t*)&params_;
}

void Jp8000Engine::patchMemoryChanged() {
    applyParams();
}

uint32_t Jp8000Engine::getStorageMagic() const {
    return JP8000_PRESET_MAGIC;
}

int Jp8000Engine::getStorageNameOffset(uint32_t magic) const {
    return magic == JP8000_PRESET_MAGIC ? (int)(sizeof(Jp8000BlobHeader) + sizeof(Jp8000Params)) : -1;
}

const char* Jp8000Engine::getStorageDefaultName() const {
    return JP8000_DEFAULT_NAME;
}

uint32_t Jp8000Engine::getStorageBlob(uint8_t* out, uint32_t maxSize, const TimbreSharedParams& shared) {
    const uint32_t paramsOffset = sizeof(Jp8000BlobHeader);
    const uint32_t nameOffset = paramsOffset + sizeof(Jp8000Params);
    const uint32_t sharedOffset = nameOffset + JP8000_NAME_LEN;
    const uint32_t total = sharedOffset + sizeof(TimbreSharedParams);
    if (maxSize < total) {
        return 0;
    }

    Jp8000BlobHeader header;
    header.version = JP8000_BLOB_VERSION;
    header.paramCount = (uint16_t)JP8000_PARAM_COUNT;
    memcpy(out, &header, sizeof(header));
    memcpy(out + paramsOffset, &params_, sizeof(Jp8000Params));
    memcpy(out + nameOffset, shared.presetName, 13);
    memcpy(out + sharedOffset, &shared, sizeof(TimbreSharedParams));
    return total;
}

bool Jp8000Engine::loadStorageBlob(const uint8_t* in, uint32_t size, uint32_t magic) {
    (void)magic;

    const uint32_t paramsOffset = sizeof(Jp8000BlobHeader);
    const uint32_t nameOffset = paramsOffset + sizeof(Jp8000Params);
    const uint32_t sharedOffset = nameOffset + JP8000_NAME_LEN;
    if (size < sharedOffset + sizeof(TimbreSharedParams)) {
        return false;
    }

    Jp8000BlobHeader header;
    memcpy(&header, in, sizeof(header));
    if (header.version != JP8000_BLOB_VERSION || header.paramCount != JP8000_PARAM_COUNT) {
        // A preset from another build: refuse it and keep the current sound
        // rather than loading a misaligned patch.
        return false;
    }

    memcpy(&params_, in + paramsOffset, sizeof(Jp8000Params));
    TimbreSharedParams shared;
    memcpy(&shared, in + sharedOffset, sizeof(shared));
    timbre_->setSharedParams(shared);
    applyParams();
    if (ownsCore()) {
        jpCore.clearDelayLine();
    }
    return true;
}
