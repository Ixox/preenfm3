#include "sd_card.h"

#include "adafruit_802_sd.h"
#include "preenfm3_pins.h"

#define SPI_SD_TIMEOUT ((uint32_t)100000000)

static bool isSdmmc(void) {
    return pfm3BoardType == PFM3_LQFP176_V3;
}

int32_t sdCardInit(void) {
    return isSdmmc() ? sdmmcInit() : ADAFRUIT_802_SD_Init(0);
}

int32_t sdCardDeInit(void) {
    return isSdmmc() ? sdmmcDeInit() : ADAFRUIT_802_SD_DeInit(0);
}

bool sdCardIsReady(void) {
    return isSdmmc() ? sdmmcIsReady() : ADAFRUIT_802_SD_GetCardState(0) == BSP_ERROR_NONE;
}

uint32_t sdCardGetSectorCount(void) {
    if (isSdmmc()) {
        return sdmmcGetSectorCount();
    }
    ADAFRUIT_802_SD_CardInfo_t info;
    return ADAFRUIT_802_SD_GetCardInfo(0, &info) == BSP_ERROR_NONE ? info.LogBlockNbr : 0;
}

int32_t sdCardRead(void* buffer, uint32_t sector, uint32_t count, bool useDMA) {
    if (isSdmmc()) {
        return sdmmcRead(buffer, sector, count);
    }
    return PFM3_SD_ReadBlocks((uint32_t*)buffer, sector, count, SPI_SD_TIMEOUT, useDMA);
}

int32_t sdCardWrite(const void* buffer, uint32_t sector, uint32_t count, bool useDMA) {
    if (isSdmmc()) {
        return sdmmcWrite(buffer, sector, count);
    }
    return PFM3_SD_WriteBlocks((uint32_t*)buffer, sector, count, SPI_SD_TIMEOUT, useDMA);
}
