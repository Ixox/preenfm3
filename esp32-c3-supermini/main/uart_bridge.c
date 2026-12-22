/*
 * This file is part of the PreenFM3 project - see LICENSE.
 * SPDX-License-Identifier: MIT
 * Author: Xavier Hosxe (c) 2026
 */

#include "uart_bridge.h"

#include "ble_midi.h"
#include "download_mode.h"

#include <string.h>

#include "driver/uart.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define TAG "uart_bridge"

#define UART_BRIDGE_PORT UART_NUM_0
#define UART_BRIDGE_TX_GPIO 21
#define UART_BRIDGE_RX_GPIO 20
#define UART_BRIDGE_BAUD 115200
#define UART_BRIDGE_RX_BUF 4096
#define UART_BRIDGE_TX_BUF 2048

static SemaphoreHandle_t tx_mutex;

static const char boot_cmd[] = "BOOTLOADER\n";
#define BOOT_CMD_LEN (sizeof(boot_cmd) - 1)
static uint8_t cmd_buf[BOOT_CMD_LEN];
static size_t cmd_len;

typedef struct {
    uint8_t status;
    uint8_t running_status;
    uint8_t expected;
    uint8_t data_count;
    uint8_t data[2];
    bool in_sysex;
} midi_parser_t;

static midi_parser_t midi;

/* Feed one raw MIDI byte from the STM32 into the parser, expanding running
 * status and SysEx and forwarding messages to the BLE-MIDI sender.
 * Called by uart_rx_task (and command_flush_prefix) for each UART RX byte. */
static void midi_parse_byte(uint8_t b)
{
    /* System Real-Time (0xF8-0xFF): single-byte messages that may occur
     * anywhere, even inside SysEx, and do not affect running status. */
    if (b >= 0xF8) {
        ble_midi_send_message(&b, 1);
        return;
    }

    if (midi.in_sysex) {
        /* End of Exclusive (EOX, 0xF7): closes the SysEx message. */
        if (b == 0xF7) {
            ble_midi_send_sysex_end();
            midi.in_sysex = false;
            midi.status = 0;
            midi.expected = 0;
            midi.data_count = 0;
            midi.running_status = 0;
        /* Status byte inside SysEx (missing EOX): abort SysEx and parse it
         * as the start of a new message. */
        } else if (b & 0x80) {
            ble_midi_send_sysex_end();
            midi.in_sysex = false;
            midi.status = 0;
            midi.expected = 0;
            midi.data_count = 0;
            midi.running_status = 0;
            midi_parse_byte(b);
        } else {
            ble_midi_send_sysex_data(&b, 1);
        }
        return;
    }

    /* Status bytes have the MSB set (0x80-0xFF); data bytes are 0x00-0x7F. */
    if (b & 0x80) {
        /* Start of Exclusive (0xF0): begin a SysEx message. */
        if (b == 0xF0) {
            ble_midi_send_sysex_start();
            midi.in_sysex = true;
            midi.status = 0;
            midi.expected = 0;
            midi.data_count = 0;
            midi.running_status = 0;
            return;
        }
        /* System Common (0xF1-0xF7): cancels running status; 0xF2 takes
         * 2 data bytes, 0xF1/0xF3 take 1, the others none. */
        if (b >= 0xF0) {
            midi.running_status = 0;
            uint8_t need = (b == 0xF2) ? 2 : ((b == 0xF1 || b == 0xF3) ? 1 : 0);
            if (need == 0) {
                ble_midi_send_message(&b, 1);
                midi.status = 0;
                midi.expected = 0;
                midi.data_count = 0;
            } else {
                midi.status = b;
                midi.expected = need;
                midi.data_count = 0;
            }
            return;
        }
        midi.status = b;
        midi.running_status = b;
        midi.expected = ((b & 0xF0) == 0xC0 || (b & 0xF0) == 0xD0) ? 1 : 2;
        midi.data_count = 0;
        return;
    }

    if (midi.status != 0 && midi.expected > 0) {
        midi.data[midi.data_count++] = b;
        if (midi.data_count == midi.expected) {
            uint8_t msg[3];
            msg[0] = midi.status;
            for (uint8_t i = 0; i < midi.expected; i++) {
                msg[i + 1] = midi.data[i];
            }
            ble_midi_send_message(msg, midi.expected + 1);
            midi.data_count = 0;
            if (midi.status >= 0xF0) {
                midi.status = 0;
                midi.expected = 0;
            }
        }
    }
}

/* Flush bytes held while matching the bootloader command into the MIDI
 * parser. Called by uart_rx_task when the UART read times out mid-prefix. */
static void command_flush_prefix(void)
{
    for (size_t i = 0; i < cmd_len; i++) {
        midi_parse_byte(cmd_buf[i]);
    }
    cmd_len = 0;
}

/* Accumulate bytes for the "BOOTLOADER\n" command, passing non-matching
 * bytes to the MIDI parser. Returns true when the full command is received.
 * Called by uart_rx_task for every byte from UART0. */
static bool command_feed(uint8_t b)
{
    cmd_buf[cmd_len++] = b;
    if (memcmp(cmd_buf, boot_cmd, cmd_len) == 0) {
        if (cmd_len == BOOT_CMD_LEN) {
            cmd_len = 0;
            return true;
        }
        return false;
    }

    size_t keep = 0;
    for (size_t k = 1; k < cmd_len; k++) {
        size_t suffix_len = cmd_len - k;
        if (memcmp(cmd_buf + k, boot_cmd, suffix_len) == 0) {
            keep = suffix_len;
            break;
        }
    }

    size_t flush = cmd_len - keep;
    for (size_t i = 0; i < flush; i++) {
        midi_parse_byte(cmd_buf[i]);
    }
    if (keep > 0) {
        memmove(cmd_buf, cmd_buf + flush, keep);
    }
    cmd_len = keep;
    return false;
}

/* Acknowledge the bootloader command on UART, wait for TX, then reset into
 * the ROM download mode and block forever. Called by uart_rx_task. */
static void enter_bootloader(void)
{
    static const char ack[] = "OK\n";
    uart_bridge_write((const uint8_t *)ack, sizeof(ack) - 1);
    uart_wait_tx_done(UART_BRIDGE_PORT, pdMS_TO_TICKS(100));
    enter_download_mode();
    vTaskDelay(portMAX_DELAY);
}

/* UART RX task (priority 10, created by uart_bridge_start): reads bytes from
 * the STM32 on UART0, detects the bootloader command, parses MIDI for BLE
 * and flushes BLE-MIDI notifications after each burst. */
static void uart_rx_task(void *arg)
{
    (void)arg;
    uint8_t buf[128];

    /* Permanent task loop: block on UART RX (20 ms timeout), yielding the
     * CPU to other FreeRTOS tasks until data arrives. */
    while (1) {
        int n = uart_read_bytes(UART_BRIDGE_PORT, buf, 1, pdMS_TO_TICKS(20));
        if (n == 1) {
            size_t avail = 0;
            uart_get_buffered_data_len(UART_BRIDGE_PORT, &avail);
            if (avail > 0) {
                if (avail > sizeof(buf) - 1) {
                    avail = sizeof(buf) - 1;
                }
                int m = uart_read_bytes(UART_BRIDGE_PORT, buf + 1, avail, 0);
                if (m > 0) {
                    n += m;
                }
            }
            for (int i = 0; i < n; i++) {
                if (command_feed(buf[i])) {
                    enter_bootloader();
                }
            }
            ble_midi_flush();
        } else {
            if (cmd_len > 0) {
                command_flush_prefix();
            }
            ble_midi_flush();
        }
    }
}

/* Called from app_main before ble_midi_init(): configures UART0 (115200 8N1
 * on GPIO20/21), installs the driver and creates the TX mutex. */
void uart_bridge_init(void)
{
    uart_config_t cfg = {
        .baud_rate = UART_BRIDGE_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    ESP_ERROR_CHECK(uart_param_config(UART_BRIDGE_PORT, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(UART_BRIDGE_PORT, UART_BRIDGE_TX_GPIO,
                                 UART_BRIDGE_RX_GPIO, UART_PIN_NO_CHANGE,
                                 UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_driver_install(UART_BRIDGE_PORT, UART_BRIDGE_RX_BUF,
                                        UART_BRIDGE_TX_BUF, 0, NULL, 0));

    tx_mutex = xSemaphoreCreateMutex();
    configASSERT(tx_mutex != NULL);
}

/* Called last from app_main: starts the UART RX task. */
void uart_bridge_start(void)
{
    /* xTaskCreate parameters:
     * uart_rx_task: task entry point that handles UART RX.
     * "uart_rx": task name for debugging and FreeRTOS task listings.
     * 4096: stack size in bytes (ESP-IDF counts stack depth in bytes).
     * NULL: no parameter passed to the task.
     * 10: task priority, high enough to drain UART promptly.
     * NULL: task handle not needed after creation. */
    xTaskCreate(uart_rx_task, "uart_rx", 4096, NULL, 10, NULL);
}

/* Send bytes on UART0 TX, serialized by a mutex. Called by the NimBLE host
 * task for BLE->UART MIDI and by enter_bootloader() for the "OK\n" reply. */
void uart_bridge_write(const uint8_t *data, size_t len)
{
    if (len == 0) {
        return;
    }
    xSemaphoreTake(tx_mutex, portMAX_DELAY);
    uart_write_bytes(UART_BRIDGE_PORT, data, len);
    xSemaphoreGive(tx_mutex);
}
