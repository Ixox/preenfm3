/*
 * This file is part of the PreenFM3 project - see LICENSE.
 * SPDX-License-Identifier: MIT
 * Author: Xavier Hosxe (c) 2026
 */

/*
 * ESP32-C3 SuperMini BLE-MIDI <-> UART bridge - application entry point.
 * See ../README.md for wiring, data flow, bootloader command and build steps.
 *
 * RTOS startup flow:
 * 1. ESP-IDF startup calls esp_startup_start_app() on CPU0.
 * 2. It creates the "main" FreeRTOS task and starts the scheduler.
 * 3. The scheduler runs main_task().
 * 4. main_task() calls app_main() once.
 * 5. app_main() initializes the peripherals, starts the tasks and returns;
 *    main_task() deletes itself and the tasks keep running.
 */

#include "ble_midi.h"
#include "led.h"
#include "uart_bridge.h"

#include "esp_err.h"
#include "nvs_flash.h"

void app_main(void)
{
    /* Initialize the flash key/value store (NVS); required by the NimBLE
     * BLE stack for its configuration storage. Erase and retry if the
     * partition has no free pages or an incompatible layout. */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    /* Initialize the LED, UART0 and the NimBLE BLE-MIDI service, then
     * start the UART RX task. */
    led_init();
    uart_bridge_init();
    ble_midi_init();
    uart_bridge_start();
}
