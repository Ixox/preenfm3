/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "Drum909Engine.h"

#include <string.h>

#include "DrumStep.h"
#include "PersistenceMagic.h"
#include "RandomTools.h"
#include "SynthState.h"
#include "Timbre.h"
#include "Voice.h"
#include "engine/common/EnginePlaces.h"

extern "C" {
#include "drum909.h"
}

static_assert(DRUM909_DRUM_COUNT == DR_NUM, "Drum909Params drum count out of sync");
static_assert(DRUM909_MAX_PARAMS == DR_MAX_PARAMS, "Drum909Params param count out of sync");
static_assert(DRUM808_MAX_PARAMS >= D8_NUM_PARAMS, "Drum909Params 808 param count out of sync");
static_assert(DRUM909_CONTEXT_808 == DR_KIT + 1, "Drum909Params contexts out of sync");
// ALIGNED_PATCH_SIZE (1024) minus the 5-byte magic.
static_assert(sizeof(Drum909Params) + 16 + sizeof(TimbreSharedParams) <= 1024 - 5, "Drum909 storage blob exceeds the preset payload");

// Off DTCMRAM (which is tight).
static drum909_t drum909Kits_[DRUM909_KITS] __attribute__((section(".ram_d1")));
static EnginePlaces<Drum909Engine, DRUM909_KITS> drum909Places_;

// Standard GM drum map; unknown notes are ignored.
static int gmNoteToDrum(int note) {
    switch (note) {
    case 35:
    case 36:
        return DR_BD;
    case 38:
    case 40:
        return DR_SD;
    case 41:
    case 43:
        return DR_LT;
    case 45:
    case 47:
        return DR_MT;
    case 48:
    case 50:
        return DR_HT;
    case 37:
        return DR_RS;
    case 39:
        return DR_CP;
    case 42:
    case 44:
        return DR_CH;
    case 46:
        return DR_OH;
#ifndef DRUM909_NO_RIDE_NO_CRASH
    case 49:
    case 57:
        return DR_CR;
    case 51:
    case 59:
        return DR_RD;
#endif
    default:
        return -1;
    }
}

static const char* const kModelNames[] = {"909", "808"};
static const char* const kTomNames[] = {"909", "808", "Conga"};
static const char* const kRimNames[] = {"909", "808", "Claves"};
static const char* const kClapNames[] = {"909", "808", "Maracas"};
static const x0x_param_t kModel909 = {"Model", 0, 0, kModelNames};
static const x0x_param_t kModel909Or808 = {"Model", 1, 0, kModelNames};
static const x0x_param_t kModelTom = {"Model", 2, 0, kTomNames};
static const x0x_param_t kModelRim = {"Model", 2, 0, kRimNames};
static const x0x_param_t kModelClap = {"Model", 2, 0, kClapNames};

const x0x_param_t* drum909ParamDesc(int paramId, int context) {
    if (context == DRUM909_CONTEXT_MODEL) {
        if (paramId < 0 || paramId >= DRUM909_DRUM_COUNT) {
            return nullptr;
        }
        if (drum909_808(paramId) < 0) {
            return &kModel909;
        }
        switch (paramId) {
        case DR_LT:
        case DR_MT:
        case DR_HT:
            return &kModelTom;
        case DR_RS:
            return &kModelRim;
        case DR_CP:
            return &kModelClap;
        default:
            return &kModel909Or808;
        }
    }
    if (context >= DRUM909_CONTEXT_808) {
        return drum808_param(drum909_808(context - DRUM909_CONTEXT_808), paramId);
    }
    return drum909_param(context, paramId);
}

int drum909ParamValue(const Drum909Params& params, int paramId, int context) {
    if (context == DRUM909_CONTEXT_MODEL) {
        return params.model[paramId];
    }
    if (context >= DRUM909_CONTEXT_808) {
        return params.pots808[context - DRUM909_CONTEXT_808][paramId];
    }
    return params.pots[context][paramId];
}

Drum909Engine::Drum909Engine() : timbre_(nullptr), synthState_(nullptr), timbreNumber_(0), carrier_(nullptr), kit_(nullptr), reverbSend_(false) {
    memset(&params_, 0, sizeof(params_));
    memset(reverbBlock_, 0, sizeof(reverbBlock_));
    resetResampler();
}

void Drum909Engine::init(Timbre* timbre, SynthState* synthState) {
    timbre_ = timbre;
    synthState_ = synthState;
    timbreNumber_ = timbre->getTimbreNumber();
    carrier_ = nullptr;
    kit_ = nullptr;
    drum909Places_.release(this);

    initNewPreset();
    resetResampler();
}

bool Drum909Engine::isSelected() const {
    return synthState_->mixerState_.instrumentState_[timbreNumber_].engine == SYNTH_ENGINE_DRUM909;
}

void Drum909Engine::placeLost() {
    kit_ = nullptr;
    __DMB();
}

// Without a free kit, the instrument is silent.
void Drum909Engine::takeKit() {
    if (timbre_->getEngine() != SYNTH_ENGINE_DRUM909) {
        return;
    }
    bool isNew;
    const int place = drum909Places_.take(this, isNew);
    if (!isNew) {
        return;
    }
    drum909_init(&drum909Kits_[place]);
    resetResampler();
    __DMB();
    kit_ = &drum909Kits_[place];
}

void Drum909Engine::resetResampler() {
    ringHead_ = 0;
    ringTail_ = 0;
    phase_ = 0.0f;
}

void Drum909Engine::applyParams() {
    if (kit_ == nullptr) {
        return;
    }
    for (int voice = 0; voice <= DR_KIT; voice++) {
        const int count = drum909_nparams(voice);
        for (int i = 0; i < count; i++) {
            drum909_set(kit_, voice, i, params_.pots[voice][i]);
        }
    }
    for (int drum = 0; drum < DR_NUM; drum++) {
        kit_->model[drum] = params_.model[drum];
        for (int i = 0; i < D8_NUM_PARAMS; i++) {
            drum808_set(&kit_->k808, drum909_808(drum), i, params_.pots808[drum][i]);
        }
    }
    drum909_pan_settle(kit_);
}

void Drum909Engine::setDefaults() {
    memset(&params_, 0, sizeof(params_));
    for (int voice = 0; voice <= DR_KIT; voice++) {
        const int count = drum909_nparams(voice);
        for (int i = 0; i < count; i++) {
            params_.pots[voice][i] = drum909_param(voice, i)->def;
        }
    }
    for (int drum = 0; drum < DR_NUM; drum++) {
        for (int i = 0; i < D8_NUM_PARAMS; i++) {
            const x0x_param_t* desc = drum808_param(drum909_808(drum), i);
            params_.pots808[drum][i] = desc != nullptr ? desc->def : 0;
        }
    }
}

static void clampTo(uint8_t& value, const x0x_param_t* desc) {
    if (desc != nullptr && value > desc->max) {
        value = desc->max;
    }
}

void Drum909Engine::clampParams() {
    for (int voice = 0; voice <= DR_KIT; voice++) {
        for (int i = 0; i < DRUM909_MAX_PARAMS; i++) {
            clampTo(params_.pots[voice][i], drum909ParamDesc(i, voice));
        }
    }
    for (int drum = 0; drum < DR_NUM; drum++) {
        clampTo(params_.model[drum], drum909ParamDesc(drum, DRUM909_CONTEXT_MODEL));
        for (int i = 0; i < DRUM808_MAX_PARAMS; i++) {
            clampTo(params_.pots808[drum][i], drum909ParamDesc(i, DRUM909_CONTEXT_808 + drum));
        }
    }
}

void Drum909Engine::initNewPreset() {
    setDefaults();
    afterNewParamsLoad();
}

const char* const* Drum909Engine::getRandomizerNames() const {
    static const char* const names[] = {"Drums", "Decay", "Tone", "Drive"};
    return names;
}

// True when the parameter has one of these names.
static bool isNamed(const x0x_param_t* desc, const char* const* names, int count) {
    for (int i = 0; i < count; i++) {
        if (strcmp(desc->name, names[i]) == 0) {
            return true;
        }
    }
    return false;
}

// A pot around its default position.
static uint8_t randomAround(const x0x_param_t* desc, int distance) {
    const int value = desc->def + getRandomBetween(-distance, distance);
    return (uint8_t)(value < 0 ? 0 : (value > desc->max ? desc->max : value));
}

// The levels, the pans, the sends and the kit do not change.
static void randomizePot(uint8_t& value, const x0x_param_t* desc, int drums, int decay, int tone, int drive) {
    static const char* const tuneNames[] = {"Tune"};
    static const char* const decayNames[] = {"Decay", "NzDec", "Body", "Tail"};
    static const char* const toneNames[] = {"Attack", "P.Dpth", "Pitch", "Snappy", "Tone", "Noise"};
    static const char* const driveNames[] = {"Drive"};
    static const char* const distNames[] = {"Dist"};
    static const uint8_t distances[] = {0, 12, 28, 60};
    static const uint8_t decays[][2] = {{0, 0}, {15, 60}, {90, 127}, {20, 127}};
    static const uint8_t drives[][2] = {{0, 0}, {0, 15}, {8, 32}, {20, 55}};

    if (desc == nullptr) {
        return;
    }
    if (drums > 0 && isNamed(desc, tuneNames, 1)) {
        value = randomAround(desc, distances[drums]);
    } else if (decay > 0 && isNamed(desc, decayNames, 4)) {
        value = getRandomBetween(decays[decay][0], decays[decay][1]);
    } else if (tone > 0 && isNamed(desc, toneNames, 6)) {
        value = randomAround(desc, distances[tone]);
    } else if (drive > 0 && isNamed(desc, driveNames, 1)) {
        value = getRandomBetween(drives[drive][0], drives[drive][1]);
    } else if (drive > 0 && isNamed(desc, distNames, 1)) {
        value = drive == 1 ? 0 : getRandomInt(drive == 2 ? 3 : desc->max + 1);
    }
}

void Drum909Engine::randomizePreset(int operatorRandom, int envelopeTypeRandom, int imRandom, int modulationRandom) {
    for (int drum = 0; drum < DR_NUM; drum++) {
        if (operatorRandom > 0) {
            // The third model is another instrument (conga, claves, maracas).
            const int last = drum909ParamDesc(drum, DRUM909_CONTEXT_MODEL)->max;
            params_.model[drum] = getRandomInt((operatorRandom < 3 && last > 1 ? 1 : last) + 1);
        }
        for (int i = 0; i < DRUM909_MAX_PARAMS; i++) {
            randomizePot(params_.pots[drum][i], drum909ParamDesc(i, drum), operatorRandom, envelopeTypeRandom, imRandom, modulationRandom);
        }
        for (int i = 0; i < DRUM808_MAX_PARAMS; i++) {
            randomizePot(params_.pots808[drum][i], drum909ParamDesc(i, DRUM909_CONTEXT_808 + drum), operatorRandom, envelopeTypeRandom,
                         imRandom, modulationRandom);
        }
    }
    applyParams();
}

void Drum909Engine::afterNewParamsLoad() {
    takeKit();
    applyParams();
}

void Drum909Engine::bindVoice(Voice* voice) {
    const bool reClaim = carrier_ != nullptr;
    carrier_ = voice;
    voice->bindTimbre(timbre_);
    voice->playing_ = false;
    voice->released_ = false;

    // A re-claim after a steal starts from a clean kit and resampler.
    if (reClaim && kit_ != nullptr) {
        drum909_init(kit_);
        applyParams();
        resetResampler();
    }
}

// GM notes of the 808 percussions, silent when their model is not selected.
static int gmNoteToDrum808(const Drum909Params& params, int note) {
    int drum;
    int model = 2;
    switch (note) {
    case 56: // cowbell
        drum = DR_RD;
        model = 1;
        break;
    case 62:
        drum = DR_HT;
        break;
    case 63:
        drum = DR_MT;
        break;
    case 64:
        drum = DR_LT;
        break;
    case 70: // maracas
        drum = DR_CP;
        break;
    case 75: // claves
        drum = DR_RS;
        break;
    default:
        return -1;
    }
    return params.model[drum] == model ? drum : -1;
}

uint8_t Drum909Engine::getDrumCount() const {
#ifndef DRUM909_NO_RIDE_NO_CRASH
    return DR_NUM;
#else
    return DR_CR;
#endif
}

void Drum909Engine::getDrum(int drum, DrumInfo& info) const {
    // Same order as DR_BD..DR_RD.
    static const DrumInfo drums[DR_NUM] = {{36, "BD"}, {38, "SD"}, {41, "LT"}, {45, "MT"}, {48, "HT"}, {37, "RS"},
                                           {39, "CP"}, {42, "CH"}, {46, "OH"}, {49, "CR"}, {51, "RD"}};
    info = drums[drum];
    const int model = params_.model[drum];
    if (model == 2) {
        switch (drum) {
        case DR_LT:
            info.name = "LC";
            break;
        case DR_MT:
            info.name = "MC";
            break;
        case DR_HT:
            info.name = "HC";
            break;
        case DR_RS:
            info.name = "CL";
            break;
        case DR_CP:
            info.name = "MA";
            break;
        }
    } else if (model == 1 && drum == DR_RD) {
        info.name = "CB";
    }
}

int Drum909Engine::getDrumOfNote(uint8_t note) const {
    const int drum = gmNoteToDrum(note);
    return drum >= 0 ? drum : gmNoteToDrum808(params_, note);
}

void Drum909Engine::noteOn(char note, char velocity) {
    const int drum = getDrumOfNote(note & 0x7f);
    if (drum < 0 || timbre_->maxVoices_ == 0 || kit_ == nullptr) {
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

    drum909_trigger(kit_, drum, (float)(velocity & 0x7f) / 127.0f);
}

void Drum909Engine::noteOff(char note) {
    (void)note;
}

void Drum909Engine::killVoice(Voice* voice) {
    if (voice == carrier_) {
        carrier_ = nullptr;
        if (kit_ != nullptr) {
            drum909_init(kit_);
            applyParams();
            resetResampler();
        }
    }
    voice->playing_ = false;
    voice->released_ = false;
    // Not rendered anymore: the last block would be replayed forever.
    voice->emptyBuffer();
}

void Drum909Engine::noteOffVoice(Voice* voice) {
    // One-shots: a note-off does not stop the drum.
    (void)voice;
}

void Drum909Engine::noteOffVoiceQuick(Voice* voice) {
    (void)voice;
}

uint8_t Drum909Engine::voicesNextBlock() {
    reverbSend_ = false;
    if (kit_ == nullptr) {
        return 0;
    }
    for (int drum = 0; drum < DR_NUM; drum++) {
        reverbSend_ |= kit_->send_rev[drum] > 0.0f;
    }

    if (carrier_ == nullptr || !carrier_->isPlaying()) {
        memset(reverbBlock_, 0, sizeof(reverbBlock_));
        return 0;
    }

    const float step = 44100.0f / (float)PREENFM_FREQUENCY;
    const bool wasActive = drum909_active(kit_) != 0;

    // Make sure the ring holds the two samples the last output frame needs.
    const float lastOffset = phase_ + (float)(BLOCK_SIZE - 1) * step;
    while ((float)(ringHead_ - ringTail_) <= lastOffset + 1.0f) {
        float tmpL[kResampleChunk];
        float tmpR[kResampleChunk];
        float tmpRev[kResampleChunk];
        memset(tmpL, 0, sizeof(tmpL));
        memset(tmpR, 0, sizeof(tmpR));
        memset(tmpRev, 0, sizeof(tmpRev));
        drum909_render_st(kit_, tmpL, tmpR, reverbSend_ ? tmpRev : nullptr, nullptr, kResampleChunk);
        for (int i = 0; i < kResampleChunk; i++) {
            ringL_[ringHead_ & kResampleMask] = tmpL[i];
            ringR_[ringHead_ & kResampleMask] = tmpR[i];
            ringRev_[ringHead_ & kResampleMask] = tmpRev[i];
            ringHead_++;
        }
    }

    float* out = carrier_->getSampleBlock();
    // Real samples are written below: clear the "all zeros" flag so a later
    // emptyBuffer() actually zeroes the block (it is a no-op otherwise).
    carrier_->isFullOfZero_ = false;
    for (int o = 0; o < BLOCK_SIZE; o++) {
        const float p = phase_ + (float)o * step;
        const uint32_t i = (uint32_t)p;
        const float f = p - (float)i;
        const float l0 = ringL_[(ringTail_ + i) & kResampleMask];
        const float l1 = ringL_[(ringTail_ + i + 1) & kResampleMask];
        const float r0 = ringR_[(ringTail_ + i) & kResampleMask];
        const float r1 = ringR_[(ringTail_ + i + 1) & kResampleMask];
        *out++ = l0 + (l1 - l0) * f;
        *out++ = r0 + (r1 - r0) * f;
        if (reverbSend_) {
            const float v0 = ringRev_[(ringTail_ + i) & kResampleMask];
            const float v1 = ringRev_[(ringTail_ + i + 1) & kResampleMask];
            reverbBlock_[o] = v0 + (v1 - v0) * f;
        }
    }

    const float advance = phase_ + (float)BLOCK_SIZE * step;
    const uint32_t whole = (uint32_t)advance;
    phase_ = advance - (float)whole;
    ringTail_ += whole;

    const bool isActive = drum909_active(kit_) != 0;
    carrier_->fxAfterBlock(0.0f, 0.0f, 0.0f);
    if (!wasActive && !isActive) {
        carrier_->playing_ = false;
        carrier_->released_ = false;
        carrier_->emptyBuffer();
    }
    return (wasActive || isActive) ? 1 : 0;
}

void Drum909Engine::noteOnMpe(uint8_t channel, uint8_t note, uint8_t velocity) {
    (void)channel;
    (void)note;
    (void)velocity;
}

void Drum909Engine::noteOffMpe(uint8_t channel, uint8_t note, uint8_t velocity) {
    (void)channel;
    (void)note;
    (void)velocity;
}

void Drum909Engine::engineParamChanged(int paramId, int context, float oldValue, float newValue) {
    (void)oldValue;
    const x0x_param_t* desc = drum909ParamDesc(paramId, context);
    if (context < 0 || desc == nullptr) {
        return;
    }
    int value = (int)(newValue + 0.5f);
    if (value < 0) {
        value = 0;
    } else if (value > (int)desc->max) {
        value = (int)desc->max;
    }

    if (context == DRUM909_CONTEXT_MODEL) {
        // The sound that plays goes on, the next hit has the new model.
        params_.model[paramId] = (uint8_t)value;
        if (kit_ != nullptr) {
            kit_->model[paramId] = (uint8_t)value;
        }
    } else if (context >= DRUM909_CONTEXT_808) {
        const int drum = context - DRUM909_CONTEXT_808;
        params_.pots808[drum][paramId] = (uint8_t)value;
        if (kit_ != nullptr) {
            drum808_set(&kit_->k808, drum909_808(drum), paramId, value);
        }
    } else {
        params_.pots[context][paramId] = (uint8_t)value;
        if (kit_ != nullptr) {
            drum909_set(kit_, context, paramId, value);
        }
    }
}

uint8_t* Drum909Engine::getPatchMemory() {
    return (uint8_t*)&params_;
}

void Drum909Engine::patchMemoryChanged() {
}

uint32_t Drum909Engine::getStorageMagic() const {
    return DRUM909_PRESET_MAGIC_V2;
}

// Size of the parameters in a preset, 0 when it is not one of this engine.
static uint32_t paramsSize(uint32_t magic) {
    switch (magic) {
    case DRUM909_PRESET_MAGIC_V2:
        return sizeof(Drum909Params);
    case DRUM909_PRESET_MAGIC:
        return sizeof(Drum909Params::pots);
    default:
        return 0;
    }
}

int Drum909Engine::getStorageNameOffset(uint32_t magic) const {
    const uint32_t size = paramsSize(magic);
    return size != 0 ? (int)size : -1;
}

const char* Drum909Engine::getStorageDefaultName() const {
    return "909";
}

uint32_t Drum909Engine::getStorageBlob(uint8_t* out, uint32_t maxSize, const TimbreSharedParams& shared) {
    const uint32_t nameOffset = sizeof(Drum909Params);
    const uint32_t sharedOffset = nameOffset + 16;
    if (maxSize < sharedOffset + sizeof(TimbreSharedParams)) {
        return 0;
    }
    memcpy(out, &params_, sizeof(Drum909Params));
    memcpy(out + nameOffset, shared.presetName, 13);
    memcpy(out + sharedOffset, &shared, sizeof(TimbreSharedParams));
    return sharedOffset + sizeof(TimbreSharedParams);
}

bool Drum909Engine::loadStorageBlob(const uint8_t* in, uint32_t size, uint32_t magic) {
    const uint32_t nameOffset = paramsSize(magic);
    if (nameOffset == 0) {
        return false;
    }

    const uint32_t sharedOffset = nameOffset + 16;
    if (size < sharedOffset + sizeof(TimbreSharedParams)) {
        return false;
    }

    // A preset from before the 808 models keeps their defaults, and plays the 909.
    setDefaults();
    memcpy(&params_, in, nameOffset);
    clampParams();

    TimbreSharedParams shared;
    memcpy(&shared, in + sharedOffset, sizeof(shared));
    timbre_->setSharedParams(shared);
    afterNewParamsLoad();
    return true;
}
