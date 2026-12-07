#include "usb_glue.h"
#include "main.h"
#include "tusb.h"
#include "usb_audio_tx.h"
#include "usb_console.h"
#include "usb_descriptors.h"
#include "usb_midi.h"

void usbInit(int mode) {
    __HAL_RCC_GPIOA_CLK_ENABLE();

    GPIO_InitTypeDef gpio = {0};
    gpio.Pin = GPIO_PIN_11 | GPIO_PIN_12;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    gpio.Alternate = GPIO_AF10_OTG1_FS;
    HAL_GPIO_Init(GPIOA, &gpio);

    __HAL_RCC_USB_OTG_FS_CLK_ENABLE();
    HAL_NVIC_SetPriority(OTG_FS_IRQn, 4, 0);
    HAL_NVIC_EnableIRQ(OTG_FS_IRQn);
    HAL_PWREx_EnableUSBVoltageDetector();

    usbDescriptorsSetMode(mode);
    usbAudioInit(mode);
    tusb_init();
}

static volatile uint32_t usbTaskCallCounter = 0;
static volatile uint32_t usbSdWaitHookCallCounter = 0;

void usbTask(void) {
    usbTaskCallCounter++;
    tud_task();
    usbMidiTask();
    usbAudioTask();
    usbConsoleTask();
}

/*
 * USB service for a main-loop stall inside the SD driver.
 *
 * Audio is not handled here any more: the 1 kHz SysTick drains the UAC2 OUT
 * FIFO and tops up the IN FIFO, so the audio path no longer depends on the
 * main loop at all. What is left is worth keeping, because a card programming
 * busy period can last 100+ ms:
 *  - tud_task() moves USB events (control transfers, alt settings),
 *  - usbMidiTask() drains the MIDI RX FIFO, which is only 64 B deep and would
 *    otherwise overflow after a few milliseconds of MIDI input.
 *
 * usbConsoleTask() is deliberately excluded: the console can call FatFs, and
 * re-entering the storage stack from inside the SD driver would corrupt it.
 */
static void usbServiceNoConsole(void) {
    tud_task();
    usbMidiTask();
}

void sdWaitHook(void) {
    usbSdWaitHookCallCounter++;
    usbServiceNoConsole();
}

uint32_t usbTaskCallCount(void) {
    return usbTaskCallCounter;
}

uint32_t usbSdWaitHookCallCount(void) {
    return usbSdWaitHookCallCounter;
}

void usbResetCallCounters(void) {
    usbTaskCallCounter = 0;
    usbSdWaitHookCallCounter = 0;
}

uint32_t tusb_time_millis_api(void) {
    return HAL_GetTick();
}