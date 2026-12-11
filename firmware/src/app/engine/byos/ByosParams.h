/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef BYOS_PARAMS_H_
#define BYOS_PARAMS_H_

enum ByosParamId {
    BYOS_PARAM_PWM = 0,
    BYOS_PARAM_ATTACK = 1,
    BYOS_PARAM_RELEASE = 2,
    BYOS_PARAM_NONE = 0xFF
};

struct ByosParams {
    float pwm; // pulse width, 0..1 (0.5 = square)
    float attack;
    float release;
};

enum ByosControlChange { BYOS_CC_PWM = 46, BYOS_CC_ATTACK = 48, BYOS_CC_RELEASE = 49 };

#endif
