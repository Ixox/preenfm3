/*
 * This file is part of the PreenFM3 project - see LICENSE.
 * SPDX-License-Identifier: MIT
 * Author: Xavier Hosxe (c) 2026
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

void ble_midi_init(void);

void ble_midi_send_message(const uint8_t *msg, size_t len);
void ble_midi_send_sysex_start(void);
void ble_midi_send_sysex_data(const uint8_t *data, size_t len);
void ble_midi_send_sysex_end(void);
void ble_midi_flush(void);
