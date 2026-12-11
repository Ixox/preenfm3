/*
 * Copyright 2026 Xavier Hosxe
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "Jp8000Sysex.h"

#include <string.h>

namespace Jp8000Sysex {

namespace {

constexpr uint8_t kRoland        = 0x41;
constexpr uint8_t kModelMsb      = 0x00;
constexpr uint8_t kModelLsb      = 0x06;
constexpr uint8_t kCommandDt1    = 0x12;
constexpr uint8_t kSysexEnd      = 0xF7;

// Header (manufacturer, device, model, command, 4 address bytes) and the two
// trailing bytes (checksum, F7).
constexpr uint16_t kHeaderBytes  = 9;
constexpr uint16_t kTrailerBytes = 2;

// The highest patch offset JpMap::applyPatch reads is 0x49 (oscillator shift),
// so a payload shorter than 0x4A cannot describe a patch. That is 74 bytes;
// the JP-8000 sends 239 and the JP-8080 248, and both pass.
constexpr uint16_t kMinPayload   = 0x4A;

bool isPatchAddress(const uint8_t* addr, uint8_t* part) {
    // 01 00 40 00 / 01 00 42 00: the performance temporary area, upper and
    // lower patch. Both machines put the patch a librarian exported here.
    if (addr[0] == 0x01 && addr[1] == 0x00 && (addr[2] == 0x40 || addr[2] == 0x42)) {
        *part = (addr[2] == 0x42) ? 1 : 0;
        return true;
    }
    // 02 xx xx xx: the user patch bank (A11..B88, 0x200 apart). Single part.
    if (addr[0] == 0x02) {
        *part = 0;
        return true;
    }
    // 03 pp 40 00 / 03 pp 42 00: the two parts inside a user performance. This
    // is where a JP-8000 performance dump carries each patch, and it is the
    // address the vendored importer was written against. The performance's
    // own fields (03 pp 00/10/11) are far shorter than a patch and fail the
    // length check below.
    if (addr[0] == 0x03 && (addr[2] == 0x40 || addr[2] == 0x42)) {
        *part = (addr[2] == 0x42) ? 1 : 0;
        return true;
    }
    // 00 system, 01 xx other performance fields, 09 motion control: not a
    // patch.
    return false;
}

} // namespace

bool parse(const uint8_t* msg, uint16_t size, Patch* out) {
    if (msg == nullptr || size < kHeaderBytes + kMinPayload + kTrailerBytes) {
        return false;
    }
    if (msg[0] != kRoland || msg[2] != kModelMsb || msg[3] != kModelLsb || msg[4] != kCommandDt1) {
        return false;
    }
    if (msg[size - 1] != kSysexEnd) {
        return false;
    }

    uint8_t part = 0;
    if (!isPatchAddress(msg + 5, &part)) {
        return false;
    }

    // Roland checksum: address + payload + checksum sums to zero mod 128.
    // Rejected on mismatch rather than imported anyway: a bad checksum means a
    // corrupt file, and a patch that plays something else is worse than one
    // that does not load.
    const uint16_t payloadSize = (uint16_t)(size - kHeaderBytes - kTrailerBytes);
    uint8_t sum = 0;
    for (uint16_t i = 5; i < size - 1; i++) {
        sum += msg[i];
    }
    if ((sum & 0x7F) != 0) {
        return false;
    }

    memset(out->data, 0, sizeof(out->data));
    const uint16_t copy = payloadSize < JT::JpMap::kPatchBytes ? payloadSize : JT::JpMap::kPatchBytes;
    memcpy(out->data, msg + kHeaderBytes, copy);
    out->length = (uint8_t)copy;
    out->part = part;
    return true;
}

int name(const Patch& patch, char out[17]) {
    int length = 0;
    for (int i = 0; i < 16; i++) {
        const uint8_t c = patch.data[i];
        if (c == 0) {
            break;
        }
        out[length++] = (char)c;
    }
    // Space-padded on the right.
    while (length > 0 && out[length - 1] == ' ') {
        length--;
    }
    out[length] = 0;
    return length;
}

} // namespace Jp8000Sysex