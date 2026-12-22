/*
 * This file is part of the PreenFM3 project - see LICENSE.
 * SPDX-License-Identifier: MIT
 * Author: Xavier Hosxe (c) 2026
 */

/*
 * BLE-MIDI <-> UART bridge for the ESP32-C3 SuperMini.
 * See ../README.md for the overall description, wiring and data flow.
 *
 * Exposes the BLE-MIDI GATT service "PreenFM3" using NimBLE and bridges it
 * to UART0 connected to the STM32H7.
 *
 * BLE -> UART flow (NimBLE host task):
 * 1. ble_midi_init() (called from app_main) registers the GATT service with
 *    ble_midi_access() as the characteristic callback and starts the NimBLE host.
 * 2. The host syncs and advertises "PreenFM3"; a central connects and writes
 *    the BLE-MIDI characteristic.
 * 3. NimBLE calls ble_midi_access() for that write; it copies the packet and
 *    calls ble_midi_decode_packet().
 * 4. ble_midi_decode_packet() strips BLE-MIDI headers/timestamps and rebuilds
 *    the raw MIDI stream.
 * 5. raw_emit() buffers bytes and uart_bridge_write() sends them on UART0 TX.
 *
 * UART -> BLE: MIDI bytes from the STM32 are wrapped in BLE-MIDI
 * notifications and sent to the connected central (UART RX task).
 * Also tracks connection/subscription state and restarts advertising.
 */

#include "ble_midi.h"

#include "led.h"
#include "uart_bridge.h"

#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#define TAG "ble_midi"
#define BLE_MIDI_NAME "PreenFM3"
#define BLE_MIDI_MAX_PACKET 20

/* Standard BLE-MIDI service UUID (03B80E5A-EDE8-4B33-A751-6CE34EC4C700),
 * in little-endian byte order as expected by NimBLE. */
static const ble_uuid128_t ble_midi_svc_uuid = BLE_UUID128_INIT(
    0x00, 0xC7, 0xC4, 0x4E, 0xE3, 0x6C, 0x51, 0xA7,
    0x33, 0x4B, 0xE8, 0xED, 0x5A, 0x0E, 0xB8, 0x03);

/* Standard BLE-MIDI characteristic UUID (7772E5DB-3868-4112-A1A9-F2669D106BF3),
 * in little-endian byte order as expected by NimBLE. */
static const ble_uuid128_t ble_midi_chr_uuid = BLE_UUID128_INIT(
    0xF3, 0x6B, 0x10, 0x9D, 0x66, 0xF2, 0xA9, 0xA1,
    0x12, 0x41, 0x68, 0x38, 0xDB, 0xE5, 0x72, 0x77);

static uint8_t own_addr_type;
static uint16_t chr_val_handle;
static volatile uint16_t conn_handle = BLE_HS_CONN_HANDLE_NONE;
static volatile bool notify_enabled;

static uint8_t pending_pkt[BLE_MIDI_MAX_PACKET];
static size_t pending_len;
static uint8_t pending_ts_high;
static bool sysex_active;

void ble_store_config_init(void);

static int ble_midi_gap_event(struct ble_gap_event *event, void *arg);

/* Return the low 13 bits of the current millisecond time, used for
 * BLE-MIDI timestamps. Called by the ble_midi_send_* helpers. */
static uint16_t current_timestamp(void)
{
    return (uint16_t)((esp_timer_get_time() / 1000) & 0x1FFF);
}

/* Build the BLE-MIDI packet header byte from the timestamp high bits.
 * Called by packet_start(). */
static uint8_t ts_header(uint16_t ts)
{
    return (uint8_t)(0x80 | ((ts >> 7) & 0x3F));
}

/* Build a BLE-MIDI timestampLow byte from the timestamp low bits.
 * Called when adding a message to a pending notification. */
static uint8_t ts_low(uint16_t ts)
{
    return (uint8_t)(0x80 | (ts & 0x7F));
}

/* Start a new pending BLE-MIDI notification with its header byte.
 * Called by ble_midi_send_* when a new packet is needed. */
static void packet_start(uint16_t ts)
{
    pending_pkt[0] = ts_header(ts);
    pending_len = 1;
    pending_ts_high = (uint8_t)((ts >> 7) & 0x3F);
}

/* Send one notification to the connected central and pulse the LED;
 * drops the packet if no central is connected/subscribed. Called by packet_flush(). */
static void ble_midi_notify(const uint8_t *data, size_t len)
{
    if (len == 0) {
        return;
    }
    led_activity();
    if (!notify_enabled || conn_handle == BLE_HS_CONN_HANDLE_NONE) {
        return;
    }

    struct os_mbuf *om = ble_hs_mbuf_from_flat(data, len);
    if (om == NULL) {
        return;
    }
    ble_gatts_notify_custom(conn_handle, chr_val_handle, om);
}

/* Send the pending notification if non-empty and reset it.
 * Called by the ble_midi_send_* helpers and ble_midi_flush(). */
static void packet_flush(void)
{
    if (pending_len > 1) {
        ble_midi_notify(pending_pkt, pending_len);
    }
    pending_len = 0;
}

/* Queue one complete MIDI message from the STM32 into a BLE-MIDI
 * notification, batching while it fits; 0xF0 starts SysEx instead.
 * Called by midi_parse_byte() in the UART RX task (UART -> BLE). */
void ble_midi_send_message(const uint8_t *msg, size_t len)
{
    if (len == 0) {
        return;
    }
    if (msg[0] == 0xF0) {
        ble_midi_send_sysex_start();
        return;
    }

    uint16_t ts = current_timestamp();
    uint8_t high = (uint8_t)((ts >> 7) & 0x3F);

    if (sysex_active) {
        packet_flush();
        packet_start(ts);
        pending_pkt[pending_len++] = ts_low(ts);
        memcpy(&pending_pkt[pending_len], msg, len);
        pending_len += len;
        packet_flush();
        return;
    }

    if (pending_len == 0) {
        packet_start(ts);
    } else if (pending_ts_high != high || pending_len + 1 + len > BLE_MIDI_MAX_PACKET) {
        packet_flush();
        packet_start(ts);
    }

    pending_pkt[pending_len++] = ts_low(ts);
    memcpy(&pending_pkt[pending_len], msg, len);
    pending_len += len;
}

/* Flush pending data, mark SysEx active and start a notification with
 * timestamp + 0xF0. Called by midi_parse_byte() on Start of Exclusive. */
void ble_midi_send_sysex_start(void)
{
    packet_flush();
    sysex_active = true;

    uint16_t ts = current_timestamp();
    packet_start(ts);
    pending_pkt[pending_len++] = ts_low(ts);
    pending_pkt[pending_len++] = 0xF0;
}

/* Append SysEx data bytes to the pending notification, flushing when it
 * is full. Called by midi_parse_byte() for each SysEx data byte. */
void ble_midi_send_sysex_data(const uint8_t *data, size_t len)
{
    if (!sysex_active) {
        return;
    }

    for (size_t i = 0; i < len; i++) {
        if (pending_len == 0) {
            packet_start(current_timestamp());
        } else if (pending_len >= BLE_MIDI_MAX_PACKET) {
            packet_flush();
            packet_start(current_timestamp());
        }
        pending_pkt[pending_len++] = data[i];
    }
}

/* Flush pending SysEx data, send timestamp + 0xF7 (EOX) and clear
 * sysex_active. Called by midi_parse_byte() at end/abort of SysEx. */
void ble_midi_send_sysex_end(void)
{
    packet_flush();

    uint16_t ts = current_timestamp();
    packet_start(ts);
    pending_pkt[pending_len++] = ts_low(ts);
    pending_pkt[pending_len++] = 0xF7;
    packet_flush();

    sysex_active = false;
}

/* Flush any pending BLE-MIDI notification. Called by uart_rx_task()
 * after each UART RX burst or timeout. */
void ble_midi_flush(void)
{
    packet_flush();
}

/* Append one decoded raw MIDI byte to the UART output buffer, sending it
 * when the buffer is full and pulsing the LED at burst start.
 * Called by ble_midi_decode_packet(). */
static void raw_emit(uint8_t *buf, size_t *len, uint8_t b)
{
    if (*len == 256) {
        uart_bridge_write(buf, *len);
        *len = 0;
    }
    if (*len == 0) {
        led_activity();
    }
    buf[(*len)++] = b;
}

/* Decode a BLE-MIDI write packet: strip header/timestamps, rebuild the raw
 * MIDI stream (running status, SysEx, system messages) and send it to the
 * STM32 over UART. Called by ble_midi_access() (BLE -> UART). */
static void ble_midi_decode_packet(const uint8_t *pkt, size_t n)
{
    if (n < 2 || (pkt[0] & 0xC0) != 0x80) {
        return;
    }

    uint8_t raw[256];
    size_t raw_len = 0;
    size_t i = 1;
    uint8_t running = 0;
    bool in_sysex = false;
    bool need_timestamp = true;

    /* A packet starting with a data byte is a SysEx continuation. */
    if ((pkt[i] & 0x80) == 0) {
        in_sysex = true;
        need_timestamp = false;
    }

    while (i < n) {
        if (in_sysex) {
            uint8_t b = pkt[i];
            if ((b & 0x80) == 0) {
                raw_emit(raw, &raw_len, b);
                i++;
                continue;
            }

            /* A timestamp low byte precedes SysEx end or a realtime byte. */
            i++;
            if (i >= n) {
                break;
            }
            b = pkt[i];
            if (b == 0xF7) {
                raw_emit(raw, &raw_len, b);
                i++;
                in_sysex = false;
                running = 0;
                need_timestamp = true;
                continue;
            }
            if (b >= 0xF8) {
                raw_emit(raw, &raw_len, b);
                i++;
                continue;
            }

            /* Another non-realtime status ends SysEx. */
            in_sysex = false;
            running = 0;
            need_timestamp = false;
        } else if (need_timestamp) {
            if ((pkt[i] & 0x80) != 0) {
                i++;
                if (i >= n) {
                    break;
                }
            }
            need_timestamp = false;
        }

        uint8_t b = pkt[i];
        if (b & 0x80) {
            if (b >= 0xF8) {
                raw_emit(raw, &raw_len, b);
                i++;
                need_timestamp = true;
                continue;
            }
            if (b == 0xF0) {
                raw_emit(raw, &raw_len, b);
                i++;
                in_sysex = true;
                running = 0;
                need_timestamp = false;
                continue;
            }
            if (b >= 0xF0) {
                running = 0;
                raw_emit(raw, &raw_len, b);
                i++;
                uint8_t need = (b == 0xF2) ? 2 : ((b == 0xF1 || b == 0xF3) ? 1 : 0);
                uint8_t got = 0;
                while (got < need && i < n) {
                    uint8_t d = pkt[i];
                    if (d & 0x80) {
                        break;
                    }
                    raw_emit(raw, &raw_len, d);
                    i++;
                    got++;
                }
                need_timestamp = true;
                continue;
            }

            running = b;
            raw_emit(raw, &raw_len, b);
            i++;
            uint8_t need = ((b & 0xF0) == 0xC0 || (b & 0xF0) == 0xD0) ? 1 : 2;
            uint8_t got = 0;
            while (got < need && i < n) {
                uint8_t d = pkt[i];
                if (d & 0x80) {
                    break;
                }
                raw_emit(raw, &raw_len, d);
                i++;
                got++;
            }
            need_timestamp = true;
            continue;
        }

        /* Data byte at a message boundary uses running status. */
        if (running != 0) {
            raw_emit(raw, &raw_len, running);
            uint8_t need = ((running & 0xF0) == 0xC0 || (running & 0xF0) == 0xD0) ? 1 : 2;
            uint8_t got = 0;
            while (got < need && i < n) {
                uint8_t d = pkt[i];
                if (d & 0x80) {
                    break;
                }
                raw_emit(raw, &raw_len, d);
                i++;
                got++;
            }
        } else {
            i++;
        }
        need_timestamp = true;
    }

    if (raw_len > 0) {
        uart_bridge_write(raw, raw_len);
    }
}

/* GATT characteristic callback: a write triggers BLE->UART decoding, a
 * read returns empty. Called by NimBLE on the host task. */
static int ble_midi_access(uint16_t conn_handle_arg, uint16_t attr_handle,
                           struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle_arg;
    (void)attr_handle;
    (void)arg;

    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        static uint8_t write_buf[512];
        uint16_t len = 0;
        if (OS_MBUF_PKTLEN(ctxt->om) > sizeof(write_buf)) {
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        }
        if (ble_hs_mbuf_to_flat(ctxt->om, write_buf, sizeof(write_buf), &len) != 0) {
            return BLE_ATT_ERR_UNLIKELY;
        }
        ble_midi_decode_packet(write_buf, len);
        return 0;
    }

    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        return 0;
    }

    return BLE_ATT_ERR_UNLIKELY;
}

static const struct ble_gatt_svc_def gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &ble_midi_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]){
            {
                .uuid = &ble_midi_chr_uuid.u,
                .access_cb = ble_midi_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE |
                         BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &chr_val_handle,
            },
            {0},
        },
    },
    {0},
};

/* Set advertising data (service UUID) and scan response (device name),
 * then start connectable advertising. Called on sync, disconnect,
 * advertising completion and failed connect. */
static void ble_midi_advertise(void)
{
    struct ble_hs_adv_fields fields;
    memset(&fields, 0, sizeof(fields));
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.uuids128 = &ble_midi_svc_uuid;
    fields.num_uuids128 = 1;
    fields.uuids128_is_complete = 1;

    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "adv fields failed: %d", rc);
        return;
    }

    struct ble_hs_adv_fields rsp_fields;
    memset(&rsp_fields, 0, sizeof(rsp_fields));
    rsp_fields.name = (const uint8_t *)BLE_MIDI_NAME;
    rsp_fields.name_len = (uint8_t)strlen(BLE_MIDI_NAME);
    rsp_fields.name_is_complete = 1;

    rc = ble_gap_adv_rsp_set_fields(&rsp_fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "scan response fields failed: %d", rc);
        return;
    }

    struct ble_gap_adv_params adv_params;
    memset(&adv_params, 0, sizeof(adv_params));
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;

    rc = ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER,
                           &adv_params, ble_midi_gap_event, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "adv start failed: %d", rc);
    }
}

/* GAP event callback: tracks the connection handle and notify
 * subscription, and restarts advertising when disconnected.
 * Called by NimBLE on the host task. */
static int ble_midi_gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;

    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            conn_handle = event->connect.conn_handle;
            notify_enabled = false;
        } else {
            ble_midi_advertise();
        }
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        conn_handle = BLE_HS_CONN_HANDLE_NONE;
        notify_enabled = false;
        ble_midi_advertise();
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        ble_midi_advertise();
        return 0;

    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == chr_val_handle) {
            notify_enabled = event->subscribe.cur_notify;
        }
        return 0;

    default:
        return 0;
    }
}

/* Log a NimBLE host reset reason. Called by the NimBLE stack on reset. */
static void ble_midi_on_reset(int reason)
{
    ESP_LOGW(TAG, "NimBLE reset: %d", reason);
}

/* Host/controller sync callback: ensure an address, pick the address type
 * and start advertising. Called by NimBLE once the host is synced. */
static void ble_midi_on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc != 0) {
        ESP_LOGE(TAG, "ensure_addr failed: %d", rc);
        return;
    }
    rc = ble_hs_id_infer_auto(0, &own_addr_type);
    if (rc != 0) {
        ESP_LOGE(TAG, "id_infer_auto failed: %d", rc);
        return;
    }
    ble_midi_advertise();
}

/* NimBLE host task entry point: runs the NimBLE event loop until it is
 * deinitialized. Started by ble_midi_init(). */
static void ble_midi_host_task(void *param)
{
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

/* Called from app_main() after uart_bridge_init(): initializes NimBLE,
 * registers the BLE-MIDI GATT service and starts the NimBLE host task. */
void ble_midi_init(void)
{
    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %d", err);
        return;
    }

    ble_hs_cfg.reset_cb = ble_midi_on_reset;
    ble_hs_cfg.sync_cb = ble_midi_on_sync;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_bonding = 0;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 0;

    ble_svc_gap_init();
    ble_svc_gatt_init();

    int rc = ble_gatts_count_cfg(gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "count_cfg failed: %d", rc);
        return;
    }
    rc = ble_gatts_add_svcs(gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "add_svcs failed: %d", rc);
        return;
    }
    rc = ble_svc_gap_device_name_set(BLE_MIDI_NAME);
    if (rc != 0) {
        ESP_LOGE(TAG, "device_name_set failed: %d", rc);
    }

    ble_store_config_init();
    nimble_port_freertos_init(ble_midi_host_task);
}
