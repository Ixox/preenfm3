/*
 * This file is part of the PreenFM3 project - see LICENSE.
 * SPDX-License-Identifier: MIT
 * Author: Xavier Hosxe (c) 2026
 */

#include "download_mode.h"

#include "esp_system.h"
#include "soc/rtc_cntl_reg.h"
#include "soc/soc.h"

void enter_download_mode(void)
{
    REG_WRITE(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
    esp_restart();
}
