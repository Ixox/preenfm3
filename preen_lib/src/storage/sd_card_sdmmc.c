/*
 * SD card driver of the V3 board: SDMMC2, 4 data lines, with the DMA built into SDMMC2.
 * No interrupt: the end of a transfer is polled while USB is serviced.
 */

#include "sd_card.h"
#include "stm32h7xx_hal.h"

#include <string.h>

// PLL2R is 160 MHz: 160 / (2 * 4) = 20 MHz
#define SDMMC_CLOCK_DIV 4U

// Longest time for a transfer, and for the card to finish a write
#define SDMMC_TIMEOUT_MS 1000U

// Both in adafruit_802_sd.c
extern uint8_t dummySector[512]; // In .ram_d2c: not cached, reachable by the DMA
extern void sdServiceUsb(void);

static SD_HandleTypeDef hsd;
static bool initialized = false;

static void initPins(GPIO_TypeDef* port, uint32_t pins, uint32_t pull, uint32_t alternate) {
    GPIO_InitTypeDef GPIO_InitStruct = {0};
    GPIO_InitStruct.Pin = pins;
    GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
    GPIO_InitStruct.Pull = pull;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;
    GPIO_InitStruct.Alternate = alternate;
    HAL_GPIO_Init(port, &GPIO_InitStruct);
}

// Called by HAL_SD_Init()
void HAL_SD_MspInit(SD_HandleTypeDef* handle) {
    (void)handle;

    // The default source, PLL1Q, is too fast
    __HAL_RCC_SDMMC_CONFIG(RCC_SDMMCCLKSOURCE_PLL2);
    __HAL_RCC_SDMMC2_CLK_ENABLE();
    __HAL_RCC_SDMMC2_FORCE_RESET();
    __HAL_RCC_SDMMC2_RELEASE_RESET();

    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_GPIOG_CLK_ENABLE();

    initPins(GPIOC, GPIO_PIN_1, GPIO_NOPULL, GPIO_AF9_SDMMC2);                             // CLK
    initPins(GPIOD, GPIO_PIN_7, GPIO_PULLUP, GPIO_AF11_SDMMC2);                            // CMD
    initPins(GPIOB, GPIO_PIN_14 | GPIO_PIN_15 | GPIO_PIN_4, GPIO_PULLUP, GPIO_AF9_SDMMC2); // D0, D1, D3
    initPins(GPIOG, GPIO_PIN_11, GPIO_PULLUP, GPIO_AF10_SDMMC2);                           // D2
}

// Called by HAL_SD_DeInit()
void HAL_SD_MspDeInit(SD_HandleTypeDef* handle) {
    (void)handle;

    __HAL_RCC_SDMMC2_CLK_DISABLE();
    HAL_GPIO_DeInit(GPIOC, GPIO_PIN_1);
    HAL_GPIO_DeInit(GPIOD, GPIO_PIN_7);
    HAL_GPIO_DeInit(GPIOB, GPIO_PIN_14 | GPIO_PIN_15 | GPIO_PIN_4);
    HAL_GPIO_DeInit(GPIOG, GPIO_PIN_11);
}

int32_t sdmmcInit(void) {
    initialized = false;

    // A cleared handle makes the HAL start from scratch, also after a failure
    memset(&hsd, 0, sizeof(hsd));
    hsd.Instance = SDMMC2;
    hsd.Init.ClockEdge = SDMMC_CLOCK_EDGE_RISING;
    hsd.Init.ClockPowerSave = SDMMC_CLOCK_POWER_SAVE_DISABLE;
    hsd.Init.BusWide = SDMMC_BUS_WIDE_4B;
    hsd.Init.HardwareFlowControl = SDMMC_HARDWARE_FLOW_CONTROL_ENABLE;
    hsd.Init.ClockDiv = SDMMC_CLOCK_DIV;

    if (HAL_SD_Init(&hsd) != HAL_OK) {
        return 1;
    }
    initialized = true;
    return 0;
}

int32_t sdmmcDeInit(void) {
    if (!initialized) {
        return 0;
    }
    initialized = false;
    return HAL_SD_DeInit(&hsd) == HAL_OK ? 0 : 1;
}

bool sdmmcIsReady(void) {
    return initialized && HAL_SD_GetCardState(&hsd) == HAL_SD_CARD_TRANSFER;
}

uint32_t sdmmcGetSectorCount(void) {
    return initialized ? hsd.SdCard.LogBlockNbr : 0;
}

// The DMA needs 4-byte alignment and cannot reach the ITCM and DTCM
static bool isDmaBuffer(const void* buffer) {
    uint32_t address = (uint32_t)buffer;
    bool isTcm = address < 0x00010000U || (address >= 0x20000000U && address < 0x20020000U);
    return (address & 3U) == 0U && !isTcm;
}

// A write is finished only when the card is back in the transfer state
static int32_t waitCardReady(void) {
    uint32_t start = HAL_GetTick();
    while (!sdmmcIsReady()) {
        if (HAL_GetTick() - start > SDMMC_TIMEOUT_MS) {
            return 1;
        }
        sdServiceUsb();
    }
    return 0;
}

static int32_t waitTransferEnd(void) {
    uint32_t start = HAL_GetTick();
    while (HAL_SD_GetState(&hsd) == HAL_SD_STATE_BUSY) {
        // Interrupts are not enabled in the NVIC: the handler only reads the flags
        HAL_SD_IRQHandler(&hsd);
        if (HAL_GetTick() - start > SDMMC_TIMEOUT_MS) {
            // Stop the DMA before the buffer is used again. The card needs a new init.
            __HAL_RCC_SDMMC2_FORCE_RESET();
            __HAL_RCC_SDMMC2_RELEASE_RESET();
            initialized = false;
            return 1;
        }
        sdServiceUsb();
    }
    return hsd.ErrorCode == HAL_SD_ERROR_NONE ? 0 : 1;
}

static int32_t readSectors(uint8_t* buffer, uint32_t sector, uint32_t count) {
    if (waitCardReady() != 0 || HAL_SD_ReadBlocks_DMA(&hsd, buffer, sector, count) != HAL_OK) {
        return 1;
    }
    return waitTransferEnd();
}

static int32_t writeSectors(const uint8_t* buffer, uint32_t sector, uint32_t count) {
    if (waitCardReady() != 0) {
        return 1;
    }
    __DSB(); // The buffer must be in RAM before the DMA reads it
    if (HAL_SD_WriteBlocks_DMA(&hsd, buffer, sector, count) != HAL_OK || waitTransferEnd() != 0) {
        return 1;
    }
    return waitCardReady();
}

int32_t sdmmcRead(void* buffer, uint32_t sector, uint32_t count) {
    uint8_t* data = (uint8_t*)buffer;

    if (!initialized) {
        return 1;
    }
    if (isDmaBuffer(data)) {
        return readSectors(data, sector, count);
    }
    for (uint32_t i = 0; i < count; i++) {
        if (readSectors(dummySector, sector + i, 1) != 0) {
            return 1;
        }
        memcpy(data + i * SD_CARD_SECTOR_SIZE, dummySector, SD_CARD_SECTOR_SIZE);
    }
    return 0;
}

int32_t sdmmcWrite(const void* buffer, uint32_t sector, uint32_t count) {
    const uint8_t* data = (const uint8_t*)buffer;

    if (!initialized) {
        return 1;
    }
    if (isDmaBuffer(data)) {
        return writeSectors(data, sector, count);
    }
    for (uint32_t i = 0; i < count; i++) {
        memcpy(dummySector, data + i * SD_CARD_SECTOR_SIZE, SD_CARD_SECTOR_SIZE);
        if (writeSectors(dummySector, sector + i, 1) != 0) {
            return 1;
        }
    }
    return 0;
}
