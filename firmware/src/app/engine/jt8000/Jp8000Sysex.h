/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef JP8000_SYSEX_H_
#define JP8000_SYSEX_H_

#include <stdint.h>

#include "core/JpMap.h"

/*
 * JP-8000 / JP-8080 program DT1 -> a 248-byte JP patch.
 *
 * Both machines speak the same message and send the same bytes where it
 * matters. The JP-8000's payload is 239 bytes and the JP-8080's is 248, but the
 * difference is above offset 0x49, which is the highest byte
 * JpMap::applyPatch() reads (name, LFOs, oscillators, filter, envelopes, FX,
 * bend, glide, mono). So there is no 239 -> 248 conversion here: a short
 * payload is copied and the rest of the buffer stays zero, and both formats
 * import identically.
 *
 * The only real difference is where they put it: the JP-8000 sends a single
 * patch at 01 00 40 00 (upper) or 01 00 42 00 (lower), the JP-8080 also sends
 * its user bank at 02 xx xx xx. Both are accepted.
 */

namespace Jp8000Sysex {

// A DT1 message as MidiDecoder hands it over: the leading F0 already stripped,
// the trailing F7 still there.
struct Patch {
    uint8_t data[JT::JpMap::kPatchBytes];   // zero-filled beyond the payload
    uint8_t length;                         // payload bytes actually received
    uint8_t part;                           // 0 = upper, 1 = lower
};

// Returns true and fills `out` when `msg` is a JP program. Rejects the
// performance, system and function areas, short payloads, a bad checksum, and
// anything that is not a Roland DT1.
bool parse(const uint8_t* msg, uint16_t size, Patch* out);

// The preset name, 16 space-padded ASCII bytes at offset 0, NUL-terminated and
// trimmed. Returns the number of characters written.
int name(const Patch& patch, char out[17]);

} // namespace Jp8000Sysex

#endif