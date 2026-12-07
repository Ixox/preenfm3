# Firmware update (console command → bootloader)

This document describes the design of an in-firmware firmware update: a
**USB console command** that asks the running firmware to reboot into the
bootloader, which then verifies a CRC and flashes a fixed file from the SD card
to `0x08020000`.

Status: **design only, not implemented.**

The goal is to avoid duplicating the flashing logic in the application. The
bootloader already streams SD → flash with no practical size limit, so the
application only needs to hand over control and tell the bootloader what to do.
All validation (including the CRC check) happens in the bootloader; the
firmware does not read or check the image.

---

## 1. Why the bootloader does the flashing

The application lives at `0x08020000`
([flash_if.h:65](../bootloader/include/flash_if.h#L65)) and the bootloader in
sector 0 at `0x08000000`. A self-flash from the application would have to erase
the flash it is executing from. That needs either:

- a small erase/program/copy stub running from RAM, or
- a staging area large enough to hold the whole image.

Neither is needed here: the bootloader is already resident, already has the SD
card, TFT and FatFs working, and its flashing path
([bootloader.cpp:425](../bootloader/src/bootloader.cpp#L425),
[bootloader.cpp:472](../bootloader/src/bootloader.cpp#L472)) already handles
images larger than 1 MB by crossing from bank 1 into bank 2. Reusing it keeps
the application change tiny and the flash code in one place.

---

## 2. Handoff: RTC backup register

The firmware cannot call into the bootloader directly (different link
addresses, different vector table). It resets the MCU and leaves a marker that
the bootloader reads at startup.

The marker is a magic value in `RTC->BKP0R`, one of the RTC backup registers
(`RTC_TypeDef` at
[stm32h753xx.h:1326](../third_party/stm32h7xx/cmsis/Device/ST/STM32H7xx/Include/stm32h753xx.h#L1326),
bits at
[stm32h753xx.h:17304](../third_party/stm32h7xx/cmsis/Device/ST/STM32H7xx/Include/stm32h753xx.h#L17304)).
Backup-domain registers are **not reset by `NVIC_SystemReset()`**, so the value
survives the reset from application to bootloader.

On this board `VBAT` is tied to `VDD` (the MCU `VBAT` pin is on the `VDD` net),
so a real power loss clears the backup domain. That is the desired behaviour:
the request is a one-shot, soft-reset-only marker, and pulling the power always
leaves a clean state.

### Access requirements

- `PWR_CR1.DBP` must be set to unlock the backup domain
  ([stm32h753xx.h:14406](../third_party/stm32h7xx/cmsis/Device/ST/STM32H7xx/Include/stm32h753xx.h#L14406)).
- The RTC APB clock (`RCC_APB4ENR_RTCAPBEN`,
  [stm32h753xx.h:15916](../third_party/stm32h7xx/cmsis/Device/ST/STM32H7xx/Include/stm32h753xx.h#L15916))
  must be enabled. The PWR peripheral itself is always clocked on the H7; there
  is no separate `PWREN` gate to set.
- The bootloader's HAL config does not enable the RTC module
  (`HAL_RTC_MODULE_ENABLED` is commented out in
  [stm32h7xx_hal_conf.h](../bootloader/include/stm32h7xx_hal_conf.h)), so the
  helper touches `RTC->BKP0R` directly rather than through `HAL_RTCEx_*`.

### Magic value and filename

| Item | Value |
|------|-------|
| `PFM3_FIRMWARE_UPDATE_MAGIC` | `0x50464D33` (`"PFM3"`) |
| `PFM3_FIRMWARE_UPDATE_FILE` | `"0:/FIRMWARE.BIN"` |
| `PFM3_FIRMWARE_CRC_FILE` | `"0:/FIRMWARE.CRC"` |

Both files are 8.3-compatible, so they work with `FF_USE_LFN 0`
([ffconf.h](../third_party/fatfs/ffconf.h)).

---

## 3. Shared helper header

Both targets already link `preen_lib` and see `preen_lib/include` on their
include path ([firmware/CMakeLists.txt:110](../firmware/CMakeLists.txt#L110),
[bootloader/CMakeLists.txt:50](../bootloader/CMakeLists.txt#L50)). Add a
header-only `FirmwareUpdate.h` in
[preen_lib/include/](../preen_lib/include/), so no CMake or link change is
needed:

```c
#ifndef FIRMWAREUPDATE_H_
#define FIRMWAREUPDATE_H_

#include "stm32h7xx_hal.h"

#define PFM3_FIRMWARE_UPDATE_MAGIC 0x50464D33u
#define PFM3_FIRMWARE_UPDATE_FILE  "0:/FIRMWARE.BIN"
#define PFM3_FIRMWARE_CRC_FILE     "0:/FIRMWARE.CRC"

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

/* CRC-32/ISO-HDLC (zlib): reflected 0xEDB88320, init/xorout 0xFFFFFFFF. */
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
        if (c >= '0' && c <= '9') nibble = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') nibble = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') nibble = (uint32_t)(c - 'A' + 10);
        else break;
        if (digits >= 8) {
            return 0;   /* more than 8 hex digits */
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
```

Clearing on read makes the request one-shot: a normal reset after the update
will not flash again. The CRC helpers are used by the bootloader only; they are
kept in the shared header because the bootloader already includes it.

---

## 4. CRC sidecar (`FIRMWARE.CRC`)

The bootloader verifies the image against a sidecar file in the SD root:

| Item | Value |
|------|-------|
| `PFM3_FIRMWARE_CRC_FILE` | `"0:/FIRMWARE.CRC"` |
| Format | ASCII hex, e.g. `A1B2C3D4` |
| Accepted | optional `0x`/`0X` prefix, 1–8 hex digits, optional surrounding whitespace/newline, case-insensitive |
| Algorithm | CRC-32/ISO-HDLC (zlib): reflected `0xEDB88320`, init `0xFFFFFFFF`, xorout `0xFFFFFFFF` |
| Input | exactly `fsize` bytes of `0:/FIRMWARE.BIN` |

This matches `zlib.crc32`, Python's `zlib.crc32`, and the common `crc32`
command. To generate the sidecar on a host:

```sh
python3 -c "import zlib,sys;print('%08X'%zlib.crc32(open(sys.argv[1],'rb').read()))" firmware.bin > FIRMWARE.CRC
```

or, with the `crc32` utility:

```sh
crc32 firmware.bin > FIRMWARE.CRC
```

A software CRC is used because FatFs' internal `crc32()` is `static` (not
linkable) and the bootloader's HAL config disables the CRC peripheral
(`HAL_CRC_MODULE_ENABLED` is commented out in
[stm32h7xx_hal_conf.h](../bootloader/include/stm32h7xx_hal_conf.h)). The
helper (`pfm3Crc32Update`, `pfm3ParseCrcText`) lives in the shared
`FirmwareUpdate.h` so no new file or link change is needed.

The CRC is checked **only** by the automatic flash path triggered by the RTC
marker, never by the normal bootloader menu. A missing, malformed or mismatched
sidecar aborts the update before any flash sector is erased.

---

## 5. Firmware side: `firmware flash` console command

The USB console is polled from the main loop via `usbTask()`
([usb_glue.c:30](../firmware/src/platform/usb/usb_glue.c#L30) →
[usb_console.cpp:2257](../firmware/src/platform/usb/usb_console.cpp#L2257)).
Commands are parsed in
[executeLine()](../firmware/src/platform/usb/usb_console.cpp#L1579).

Add `#include "FirmwareUpdate.h"` and a command handler. The command is
`firmware flash`; the first word is dispatched in `executeLine()`, the second
is checked by the handler. `firmware dump` uses the same handler to send the
running image back to the host.

### No validation in the firmware

The firmware does **not** read or check the image. It only writes the marker,
replies, and resets; all validation (file presence, size, CRC) is done by the
bootloader's auto-flash path. If the file is missing or bad, the bootloader
reports it and stays in its menu.

This keeps the application change to a few lines and avoids a full image read
before the reset.

### Reply then reset

The `OK` must drain over USB before the reset, otherwise the host may see the
device disappear without a reply. So the handler sets a `rebootPending` flag
and returns; `usbConsoleTask()` performs the reset once the output state is
back to `OUT_IDLE`:

```c
/* in cmdFirmware(), "flash" branch, unconditionally */
pfm3RequestFirmwareUpdate();
sendStr("OK flashing\n");
rebootPending = true;

/* in usbConsoleTask(), after the outState switch and before reading input */
if (rebootPending && outState == OUT_IDLE) {
    __disable_irq();
    NVIC_SystemReset();
}
```

### Help text

Add to [cmdHelp()](../firmware/src/platform/usb/usb_console.cpp#L537):

```
- firmware dump  send the running firmware as a flashable bin
- firmware flash  reboot to the bootloader and flash 0:/FIRMWARE.BIN
```

---

## 6. Bootloader side

### Early check, before jumping to the application

`main()` reads the marker right after the clock is configured and before the
existing jump decisions ([main.c:99](../bootloader/src/main.c#L99),
[main.c:119](../bootloader/src/main.c#L119),
[main.c:127](../bootloader/src/main.c#L127)):

```c
#include "FirmwareUpdate.h"
...
bool updateRequested = pfm3TakeFirmwareUpdateRequest();
...
if (!updateRequested && buttonPressed == 9) { ... jump APPLICATION2 ... }
else if (!updateRequested && buttonPressed == 10) { ... jump APPLICATION3 ... }
else if (!updateRequested && buttonPressed != 6) { ... jump APPLICATION ... }
```

If an update was requested the normal auto-boot is skipped and the bootloader
stays up. `pfm3TakeFirmwareUpdateRequest()` clears the marker at the same
time.

### Auto-flash

After `bootloaderInit()` ([main.c:143](../bootloader/src/main.c#L143),
[bootloader.cpp:236](../bootloader/src/bootloader.cpp#L236)) runs:

```c
if (updateRequested) {
    autoFlashFromSD();
}
```

`autoFlashFromSD()` (declared in
[bootloader.h](../bootloader/include/bootloader.h)) runs in two passes:

1. `f_stat(PFM3_FIRMWARE_UPDATE_FILE, &fno)`; on failure show a popup and
   return to the normal bootloader menu. Reject `fno.fsize < 8` or larger than
   the application region (`USER_FLASH_END_ADDRESS - 0x08020000 + 1`, 1920 KB,
   [flash_if.h:59](../bootloader/include/flash_if.h#L59)).
2. **Verify pass** — read the BIN once and verify its CRC before touching
   flash (see below).
3. Fill a local `FirmwarePFM3File`
   ([FirmwareFile.h:26](../bootloader/include/FirmwareFile.h#L26)) with
   `name = "FIRMWARE.BIN"`, `size = fno.fsize`, `fileType = FILE_OK`.
4. Call the existing `formatFlash((int)fno.fsize)`
   ([bootloader.cpp:472](../bootloader/src/bootloader.cpp#L472)) then
   `flashFirmware(&file)`
   ([bootloader.cpp:425](../bootloader/src/bootloader.cpp#L425)).
5. `flashFirmware()` reboots into the new application on success
   ([bootloader.cpp:561](../bootloader/src/bootloader.cpp#L561)).

The bootloader stack is in RAM_D1 (`_estack = 0x24080000`,
[STM32H753VITX_FLASH.ld:60](../bootloader/STM32H753VITX_FLASH.ld#L60)), which
the DMA can reach, so `flashFirmware()`'s stack-local `FIL` is fine. The read
buffer is `d2Buffer` in `.ram_d2`
([bootloader.cpp:34](../bootloader/src/bootloader.cpp#L34)), already DMA-safe.

### Verify pass with a progress popup

The CRC check reuses the same centred popup style as formatting and flashing
([bootloader.cpp:96](../bootloader/src/bootloader.cpp#L96),
[bootloader.cpp:112](../bootloader/src/bootloader.cpp#L112)):

```c
popupFrame();
popupText("Checking", TITLE_Y, COLOR_WHITE);
popupBarFrame();

/* open FIRMWARE.BIN, stream it in BLOCK_SIZE_UINT8 chunks through d2Buffer */
uint32_t crc = 0xFFFFFFFFu;
while (offset < size) {
    f_read(&firmwareFile, d2Buffer, BLOCK_SIZE_UINT8, &byteRead);
    crc = pfm3Crc32Update(crc, (const uint8_t*)d2Buffer, byteRead);
    offset += byteRead;
    popupBarSet((int)(offset * 100 / size));
}
crc ^= 0xFFFFFFFFu;
```

Then read and parse `PFM3_FIRMWARE_CRC_FILE` with `pfm3ParseCrcText()` and
compare. Missing, malformed or mismatched CRC:

```c
popupText("CRC ERROR", TITLE_Y, COLOR_RED);
HAL_Delay(1500);
return;   /* back to the normal bootloader menu, flash untouched */
```

Only on a match does the code proceed to `formatFlash()` and `flashFirmware()`.
The verify pass and the flash pass each read the whole image, so the BIN is
read twice (~2× read time). The popup shows the check progress, exactly like
the existing "Formatting"/"Flashing" popups.

The firmware does not parse the sidecar at all; the bootloader reads
`FIRMWARE.CRC` itself during the verify pass.

### Error handling change

`flashFirmware()` currently loops forever on `f_open` failure
([bootloader.cpp:467](../bootloader/src/bootloader.cpp#L467)). For auto-flash
this should become an error popup + return, so a missing/unreadable file falls
back to the normal bootloader menu instead of hanging.

---

## 7. Flash layout and images over 1 MB

| Region | Address | Notes |
|--------|---------|-------|
| Bootloader | `0x08000000` (sector 0, 128 KB) | Never erased by the update |
| Application start | `0x08020000` (bank 1, sector 1) | `APPLICATION_ADDRESS` |
| Application end | `0x081FFFFF` | `USER_FLASH_END_ADDRESS`, 1920 KB |

The application region spans bank 1 sectors 1–7 and bank 2 sectors 0–7.
`formatFlash()` erases each 128 KB sector touched by the file, choosing the
bank and sector index from the address
([bootloader.cpp:472](../bootloader/src/bootloader.cpp#L472)). `FLASH_If_Write`
programs 32-byte flash words
([flash_if.c:106](../bootloader/src/flash_if.c#L106)). There is therefore no
1 MB cap — the earlier idea of staging into bank 2 is not used.

Sector 0 and the bootloader are never touched, so the bootloader remains
available even if a flash is interrupted.

---

## 8. End-to-end flow

```
host / user                firmware                         bootloader
-----------                --------                         ----------
"firmware flash"  ---->    pfm3RequestFirmwareUpdate()
                           send "OK flashing"
                           NVIC_SystemReset()   ---reset--->  read RTC->BKP0R
                                                               clear marker
                                                               skip app jump
                                                               init SD/TFT
                                                               autoFlashFromSD()
                                                                 stat FIRMWARE.BIN
                                                                 "Checking" popup
                                                                 CRC pass over BIN
                                                                 read FIRMWARE.CRC
                                                                 compare -> error/menu
                                                                 "Formatting" popup
                                                                 formatFlash(size)
                                                                 "Flashing" popup
                                                                 flashFirmware()
                                                                 reboot  ----> new app
```

The firmware never reads the image, so nothing is validated before the reset.
If the bootloader cannot open the file, or the CRC is missing/malformed/
mismatched, it shows an error and returns to its normal menu **without erasing
flash**.

---

## 9. Recovery

- Power loss during flashing loses the backup-domain marker, but sector 0 and
  the bootloader are intact.
- Hold **MENU** (button 6) at power-up to stay in the bootloader
  ([main.c:127](../bootloader/src/main.c#L127)) and reflash from SD with the
  normal menu, or use DFU.
- Because the marker is cleared when read, a normal reboot after a successful
  update boots the application instead of flashing again.

---

## 10. Files to change (when implementing)

Paths are relative to the repo root; see
[firmware/src/platform/usb/](../firmware/src/platform/usb/),
[bootloader/src/](../bootloader/src/) and
[preen_lib/include/](../preen_lib/include/).

| File | Change |
|------|--------|
| `preen_lib/include/FirmwareUpdate.h` | New header-only helper (magic, request, take, CRC update/parse, filenames). |
| `firmware/src/platform/usb/usb_console.cpp` | `#include`, `cmdFirmware()` (`flash`/`dump`), `firmware` dispatch, `rebootPending` reset, help lines. `flash` does no file access. |
| `bootloader/src/main.c` | Read/clear marker; guard app jumps; call `autoFlashFromSD()`. |
| `bootloader/include/bootloader.h` | Declare `autoFlashFromSD()`. |
| `bootloader/src/bootloader.cpp` | Implement `autoFlashFromSD()` (stat, "Checking" popup, CRC verify pass, then format/flash); make `flashFirmware()` return on `f_open` failure. |
| `doc/preenfm3_usb_console.md` | Add `firmware dump` / `firmware flash` to the command table. |
| `doc/hardware.md` | Short pointer to this document. |

No menu changes: the trigger is the console command only.

---

## 11. Testing

Build and flash both targets first (`cmake --build build`, then `st-flash` for
the bootloader and the application). Then:

1. `firmware flash` with a matching `FIRMWARE.BIN` + `FIRMWARE.CRC` → firmware
   replies `OK flashing` and resets; bootloader shows "Checking", verifies,
   shows "Formatting"/"Flashing", then the new application boots.
2. Missing `0:/FIRMWARE.BIN` → bootloader popup, stays in menu.
3. Missing `0:/FIRMWARE.CRC` → bootloader "CRC ERROR" popup, flash untouched.
4. Malformed `FIRMWARE.CRC` (bad hex, wrong length) → CRC error, flash
   untouched.
5. CRC mismatch → CRC error, flash untouched; the old application still boots
   after a normal reset.
6. SD card error / no card → bootloader popup, stays in menu.
7. Image larger than 1 MB (crosses into bank 2) with a valid CRC → flashes and
   boots.
8. Normal reboot after a successful update → application boots, no re-flash.
9. Power loss mid-verify → nothing was erased.
10. Power loss mid-flash → bootloader reachable with MENU at power-up.

Check the bootloader size and the firmware memory report after building;
DTCM and RAM_D1 are tight (see [AGENTS.md](../AGENTS.md)).

---

## 12. Notes and open items

- The trigger is manual and the firmware does not read the image, so the file
  is **not** consumed. The one-shot RTC marker prevents an automatic re-flash.
  If a "flash once then keep the file as a backup" policy is wanted later, add
  an `f_rename` to e.g. `FIRMWARE.BAK` after a verified flash.
- The BIN is read twice by the bootloader: once in the "Checking" pass to
  compute the CRC, then again in the "Flashing" pass. That is what lets the
  CRC be validated before any sector is erased.
- The CRC is checked only in the RTC-triggered automatic path. Manual flashing
  from the bootloader menu is unchanged.
- The bootloader has no USB console, so during the flash the host sees the
  device re-enumerate from the application to the bootloader (USB mass
  storage) and then back.
- `formatFlash()` still has a pre-existing `while(1)` on erase error; it is
  out of scope for this change but could be converted to an error return in
  the same pass.
- The "Checking" popup reuses the existing `popupFrame`/`popupText`/
  `popupBarFrame`/`popupBarSet` helpers, so no new UI code is needed.
