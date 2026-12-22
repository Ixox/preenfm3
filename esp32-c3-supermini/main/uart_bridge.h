/*
 * This file is part of the PreenFM3 project - see LICENSE.
 * SPDX-License-Identifier: MIT
 * Author: Xavier Hosxe (c) 2026
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

void uart_bridge_init(void);
void uart_bridge_start(void);
void uart_bridge_write(const uint8_t *data, size_t len);
