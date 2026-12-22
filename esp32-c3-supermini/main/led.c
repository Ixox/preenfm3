/*
 * This file is part of the PreenFM3 project - see LICENSE.
 * SPDX-License-Identifier: MIT
 * Author: Xavier Hosxe (c) 2026
 */

#include "led.h"

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define LED_GPIO GPIO_NUM_8
#define LED_ON_MS 20

static TaskHandle_t led_task_handle;

static void led_task(void *arg)
{
    (void)arg;

    while (1) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        gpio_set_level(LED_GPIO, 0);
        do {
            vTaskDelay(pdMS_TO_TICKS(LED_ON_MS));
        } while (ulTaskNotifyTake(pdTRUE, 0) > 0);
        gpio_set_level(LED_GPIO, 1);
    }
}

void led_init(void)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << LED_GPIO,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);
    gpio_set_level(LED_GPIO, 1);

    xTaskCreate(led_task, "led", 2048, NULL, 5, &led_task_handle);
}

void led_activity(void)
{
    if (led_task_handle != NULL) {
        xTaskNotifyGive(led_task_handle);
    }
}
