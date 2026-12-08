/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef PARAM_TABLE_MACROS_H_
#define PARAM_TABLE_MACROS_H_

#include <stdint.h>

#include "CommonParam.h"

/*
 * Descriptor constructors shared by the engine tables and the common tables.
 * `off` is the field offset within one element of the block.
 */
#define PARAM_FLOAT(n, mn, mx, st, off, dt, nv)                                                                                            \
    {                                                                                                                                      \
        {ParamAccess::Float, (uint16_t)(off), mn, mx, st, MidiTransform::Float100}, {                                                      \
            n, dt, nv, nullptr, nullptr, nullptr                                                                                           \
        }                                                                                                                                  \
    }
#define PARAM_ENUM(n, mx, off, nv, names)                                                                                                  \
    {                                                                                                                                      \
        {ParamAccess::Float, (uint16_t)(off), 0, mx, 1.0f, MidiTransform::Raw}, {                                                          \
            n, DISPLAY_TYPE_STRINGS, nv, names, nullptr, nullptr                                                                           \
        }                                                                                                                                  \
    }
#define PARAM_ENUM_ORDERED(n, mx, off, nv, names, ord, pos)                                                                                \
    {                                                                                                                                      \
        {ParamAccess::Float, (uint16_t)(off), 0, mx, 1.0f, MidiTransform::Raw}, {                                                          \
            n, DISPLAY_TYPE_STRINGS, nv, names, ord, pos                                                                                   \
        }                                                                                                                                  \
    }
#define PARAM_INTEGER(n, mn, mx, st, off, nv)                                                                                              \
    {                                                                                                                                      \
        {ParamAccess::Float, (uint16_t)(off), mn, mx, st, MidiTransform::Raw}, {                                                           \
            n, DISPLAY_TYPE_INT, nv, nullptr, nullptr, nullptr                                                                             \
        }                                                                                                                                  \
    }
#define PARAM_STEP_BPM(n, mn, mx, st, off, nv)                                                                                             \
    {                                                                                                                                      \
        {ParamAccess::Float, (uint16_t)(off), mn, mx, st, MidiTransform::Raw}, {                                                           \
            n, DISPLAY_TYPE_STEP_SEQ_BPM, nv, nullptr, nullptr, nullptr                                                                    \
        }                                                                                                                                  \
    }
#define PARAM_CUSTOM(n, mn, mx)                                                                                                            \
    {                                                                                                                                      \
        {ParamAccess::Custom, 0, mn, mx, 0.0f, MidiTransform::Raw}, {                                                                      \
            n, DISPLAY_TYPE_NONE, 0, nullptr, nullptr, nullptr                                                                             \
        }                                                                                                                                  \
    }
#define PARAM_ARP_STATE(n)  PARAM_CUSTOM(n, 0, 2)
#define PARAM_ARP_ACTION(n) PARAM_CUSTOM(n, 0, 7)
#define PARAM_CHAR(n, off)                                                                                                                 \
    {                                                                                                                                      \
        {ParamAccess::Char, (uint16_t)(off), 0, 127, 0.0f, MidiTransform::Raw}, {                                                          \
            n, DISPLAY_TYPE_NONE, 0, nullptr, nullptr, nullptr                                                                             \
        }                                                                                                                                  \
    }
#define PARAM_STEP(n, off)                                                                                                                 \
    {                                                                                                                                      \
        {ParamAccess::U8, (uint16_t)(off), 0, 15, 0.0f, MidiTransform::Raw}, {                                                             \
            n, DISPLAY_TYPE_NONE, 0, nullptr, nullptr, nullptr                                                                             \
        }                                                                                                                                  \
    }

static inline bool paramAccessSizeOk(ParamAccess access, uint16_t offset, uint16_t limit) {
    uint16_t size = 4;
    switch (access) {
    case ParamAccess::U8:
    case ParamAccess::Char:
        size = 1;
        break;
    case ParamAccess::U16:
        size = 2;
        break;
    case ParamAccess::Float:
    case ParamAccess::Bitfield:
    case ParamAccess::Custom:
    default:
        size = 4;
        break;
    }
    return (uint32_t)offset + size <= limit;
}

#endif /* PARAM_TABLE_MACROS_H_ */
