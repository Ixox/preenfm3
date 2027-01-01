/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef AUDIO_LOCK_H_
#define AUDIO_LOCK_H_

#include "stm32h7xx_hal.h"

/*
 * No audio interrupt during its life. The notes are played in this interrupt and can
 * give a voice to another engine: the main loop needs it to change a voice.
 */
class AudioLock {
public:
    AudioLock() : primask_(__get_PRIMASK()) {
        __disable_irq();
    }
    ~AudioLock() {
        __set_PRIMASK(primask_);
    }

private:
    AudioLock(const AudioLock&);
    AudioLock& operator=(const AudioLock&);
    uint32_t primask_;
};

#endif
