/*
 * Firmware update handoff between the application and the bootloader.
 *
 * The application sets a marker in an RTC backup register and resets. The
 * bootloader reads and clears it, then flashes FIRMWARE.BIN from the SD card.
 *
 * Header-only so both targets can include it without a new library or link
 * change. The CRC helpers are used by the bootloader only.
 */

#ifndef FIRMWAREUPDATE_H_
#define FIRMWAREUPDATE_H_

#include "stm32h7xx_hal.h"

#define PFM3_FIRMWARE_UPDATE_MAGIC 0x50464D33u
#define PFM3_DFU_REQUEST_MAGIC     0x44465531u
#define PFM3_FIRMWARE_UPDATE_FILE  "0:/FIRMWARE.BIN"
#define PFM3_FIRMWARE_CRC_FILE     "0:/FIRMWARE.CRC"

/*
 * Board marker: a reserved word of the firmware vector table, at this offset in
 * the .bin. It is 0 in every firmware for the boards before V3.
 */
#define PFM3_BOARD_MARKER_OFFSET 0x1C
#define PFM3_BOARD_MARKER_V3     0x33563350 /* "P3V3" */

/* The backup domain is protected by PWR_CR1.DBP and needs the RTC APB clock. */
static inline void pfm3UpdateEnableBackupAccess(void) {
    __HAL_RCC_RTC_CLK_ENABLE();
    SET_BIT(PWR->CR1, PWR_CR1_DBP);
}

static inline void pfm3RequestFirmwareUpdate(void) {
    pfm3UpdateEnableBackupAccess();
    RTC->BKP0R = PFM3_FIRMWARE_UPDATE_MAGIC;
    __DSB();
}

/* Returns true once if an update was requested, and clears the marker. */
static inline int pfm3TakeFirmwareUpdateRequest(void) {
    pfm3UpdateEnableBackupAccess();
    int requested = (RTC->BKP0R == PFM3_FIRMWARE_UPDATE_MAGIC);
    RTC->BKP0R = 0;
    __DSB();
    return requested;
}

/*
 * DFU handoff. The ROM bootloader only enumerates USB when it starts from a
 * real reset: entered by a direct jump it inherits the caller's peripheral
 * state, parks in its USART autobaud probe and never reaches USB. So the
 * bootloader resets and re-enters itself, and this marker makes that second
 * boot jump straight to the ROM before any peripheral is initialised.
 */
static inline void pfm3RequestDfu(void) {
    pfm3UpdateEnableBackupAccess();
    RTC->BKP1R = PFM3_DFU_REQUEST_MAGIC;
    __DSB();
}

/* Returns true once if DFU was requested, and clears the marker. */
static inline int pfm3TakeDfuRequest(void) {
    pfm3UpdateEnableBackupAccess();
    int requested = (RTC->BKP1R == PFM3_DFU_REQUEST_MAGIC);
    RTC->BKP1R = 0;
    __DSB();
    return requested;
}

/*
 * CRC-32/ISO-HDLC (zlib/PNG): reflected polynomial 0xEDB88320,
 * init and final xor 0xFFFFFFFF. Matches Python's zlib.crc32 and crc32(1).
 */
static inline uint32_t pfm3Crc32Update(uint32_t crc, const uint8_t* data, uint32_t len) {
    while (len-- != 0) {
        crc ^= *data++;
        for (int k = 0; k < 8; ++k) {
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
        }
    }
    return crc;
}

/* Parse "A1B2C3D4", optional 0x prefix, optional surrounding whitespace. */
static inline int pfm3ParseCrcText(const char* text, uint32_t len, uint32_t* out) {
    uint32_t i = 0, value = 0, digits = 0;
    while (i < len && (text[i] == ' ' || text[i] == '\t' || text[i] == '\r' || text[i] == '\n')) {
        ++i;
    }
    if (i + 1 < len && text[i] == '0' && (text[i + 1] == 'x' || text[i + 1] == 'X')) {
        i += 2;
    }
    for (; i < len; ++i) {
        char c = text[i];
        uint32_t nibble;
        if (c >= '0' && c <= '9') {
            nibble = (uint32_t)(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            nibble = (uint32_t)(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            nibble = (uint32_t)(c - 'A' + 10);
        } else {
            break;
        }
        if (digits >= 8) {
            return 0; /* more than 8 hex digits */
        }
        value = (value << 4) | nibble;
        ++digits;
    }
    if (digits == 0) {
        return 0;
    }
    *out = value;
    return 1;
}

#endif /* FIRMWAREUPDATE_H_ */
