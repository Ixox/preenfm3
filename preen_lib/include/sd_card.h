/*
 * SD card access, common to all boards:
 *   - boards before V3: SPI driver (adafruit_802_sd.c)
 *   - V3 board: SDMMC2 driver (sd_card_sdmmc.c)
 */

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

#define SD_CARD_SECTOR_SIZE 512U

// The functions that return an int32_t return 0 when they succeed
int32_t sdCardInit(void);
int32_t sdCardDeInit(void);
bool sdCardIsReady(void);
// 0 if the size cannot be read
uint32_t sdCardGetSectorCount(void);
// The V3 driver always uses DMA
int32_t sdCardRead(void* buffer, uint32_t sector, uint32_t count, bool useDMA);
int32_t sdCardWrite(const void* buffer, uint32_t sector, uint32_t count, bool useDMA);

// V3 driver. Called by sd_card.c only.
int32_t sdmmcInit(void);
int32_t sdmmcDeInit(void);
bool sdmmcIsReady(void);
uint32_t sdmmcGetSectorCount(void);
int32_t sdmmcRead(void* buffer, uint32_t sector, uint32_t count);
int32_t sdmmcWrite(const void* buffer, uint32_t sector, uint32_t count);

#ifdef __cplusplus
}
#endif
