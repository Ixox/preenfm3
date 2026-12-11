/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "SynthEngineFactory.h"
#include "PersistenceMagic.h"
#include "Storage.h"
#include "SynthEngine.h"
#include "Timbre.h"
#include "engine/EngineDescriptor.h"
#include "engine/pfm3/Preenfm3Engine.h"

#define X(ENUM, prefix, ClassName, id, folder) extern const EngineDescriptor prefix##EngineDescriptor;
#include "engine/EngineList.def"
#undef X

namespace {
const EngineDescriptor* const descriptors[] = {
#define X(ENUM, prefix, ClassName, id, folder) &prefix##EngineDescriptor,
#include "engine/EngineList.def"
#undef X
};
constexpr int kDescriptorCount = (int)(sizeof(descriptors) / sizeof(descriptors[0]));
} // namespace

int presetMagicCount() {
    int count = 0;
    for (int i = 0; i < kDescriptorCount; ++i) {
        count += descriptors[i]->magicCount;
    }
    return count;
}

const PresetMagicInfo& presetMagicAt(int index) {
    const int count = presetMagicCount();
    if (count <= 0) {
        static const PresetMagicInfo none = {0, SYNTH_ENGINE_INVALID};
        return none;
    }
    if (index < 0) {
        index = 0;
    } else if (index >= count) {
        index = count - 1;
    }
    for (int i = 0; i < kDescriptorCount; ++i) {
        const EngineDescriptor* d = descriptors[i];
        if (index < d->magicCount) {
            return d->magics[index];
        }
        index -= d->magicCount;
    }
    return descriptors[0]->magics[0];
}

const PresetMagicInfo* presetMagicInfo(uint32_t magic) {
    for (int i = 0; i < kDescriptorCount; ++i) {
        const EngineDescriptor* d = descriptors[i];
        for (int m = 0; m < d->magicCount; ++m) {
            if (d->magics[m].magic == magic) {
                return &d->magics[m];
            }
        }
    }
    return nullptr;
}

const char* presetEngineName(uint32_t magic) {
    const PresetMagicInfo* info = presetMagicInfo(magic);
    return info != nullptr ? SynthEngineFactory::getEngineDisplayName(info->engine) : nullptr;
}

int SynthEngineFactory::count() {
    return kDescriptorCount;
}

const EngineDescriptor* SynthEngineFactory::at(int index) {
    if (index < 0 || index >= kDescriptorCount) {
        return nullptr;
    }
    return descriptors[index];
}

int SynthEngineFactory::indexOf(SynthEngineType type) {
    for (int i = 0; i < kDescriptorCount; ++i) {
        if (descriptors[i]->type == type) {
            return i;
        }
    }
    return -1;
}

bool SynthEngineFactory::isEnabled(SynthEngineType type) {
    return indexOf(type) >= 0;
}

int SynthEngineFactory::maxInstances(SynthEngineType type) {
    const int index = indexOf(type);
    return index < 0 ? 0 : (int)descriptors[index]->maxInstances;
}

SynthEngineType SynthEngineFactory::defaultType() {
    // The first engine listed in EngineList.def is the fallback used when a
    // timbre references an engine that is not part of this build.
    return kDescriptorCount > 0 ? descriptors[0]->type : SYNTH_ENGINE_INVALID;
}

SynthEngineType SynthEngineFactory::engineTypeForStorageMagic(uint32_t magic) {
    const PresetMagicInfo* info = presetMagicInfo(magic);
    return info != nullptr ? info->engine : SYNTH_ENGINE_INVALID;
}

SynthEngine* SynthEngineFactory::getForStorageMagic(uint32_t magic, int timbreNumber) {
    SynthEngineType type = engineTypeForStorageMagic(magic);
    if (type == SYNTH_ENGINE_INVALID) {
        return nullptr;
    }
    return get(type, timbreNumber);
}

void SynthEngineFactory::initDsp() {
    for (int i = 0; i < kDescriptorCount; ++i) {
        if (descriptors[i]->initDsp != nullptr) {
            descriptors[i]->initDsp();
        }
    }
}

void SynthEngineFactory::bootLoad(Storage* storage) {
    for (int i = 0; i < kDescriptorCount; ++i) {
        if (descriptors[i]->bootLoad != nullptr) {
            descriptors[i]->bootLoad(storage);
        }
    }
}

void SynthEngineFactory::mainLoop() {
    for (int i = 0; i < kDescriptorCount; ++i) {
        if (descriptors[i]->mainLoop != nullptr) {
            descriptors[i]->mainLoop();
        }
    }
}

const char* SynthEngineFactory::getEngineDisplayName(SynthEngineType type) {
    int index = indexOf(type);
    return index >= 0 ? descriptors[index]->displayName : "";
}

void SynthEngineFactory::init(Timbre* timbre, SynthState* synthState) {
    const int timbreNumber = timbre->getTimbreNumber();
    for (int i = 0; i < kDescriptorCount; ++i) {
        descriptors[i]->engineFor(timbreNumber)->init(timbre, synthState);
    }
}

SynthEngine* SynthEngineFactory::get(SynthEngineType type, int timbreNumber) {
    int index = indexOf(type);
    return index >= 0 ? descriptors[index]->engineFor(timbreNumber) : nullptr;
}

Preenfm3Engine* SynthEngineFactory::getPfm3(int timbreNumber) {
    // Resolved by storage magic so this compiles (and returns nullptr) when
    // PFM3 is not listed in EngineList.def.
    return static_cast<Preenfm3Engine*>(getForStorageMagic(PRESET_VERSION2, timbreNumber));
}

void SynthEngineFactory::notifyFileChanged(FileChangeType type, const char* path) {
    for (int i = 0; i < kDescriptorCount; ++i) {
        for (int t = 0; t < NUMBER_OF_TIMBRES; ++t) {
            descriptors[i]->engineFor(t)->notifyFileChanged(type, path);
        }
    }
}
