# ESP32-C3 SuperMini BLE-MIDI <-> UART bridge

ESP-IDF firmware for the ESP32-C3 SuperMini. It exposes a standard BLE-MIDI
peripheral named `PreenFM3` and bridges the MIDI byte stream to/from UART0,
which is wired to the STM32H7.

## Wiring

UART pins are named from the ESP32 point of view:

| ESP32-C3 | Direction | STM32H7 |
|----------|-----------|---------|
| GPIO20   | RX        | TX      |
| GPIO21   | TX        | RX      |
| GND      | —         | GND     |

UART0 settings: **115200 baud, 8N1**, no flow control.

The ESP-IDF console is routed to USB Serial/JTAG (USB-C, GPIO18/19) so UART0
is free for the STM32 link.

## How it works

The firmware is built with **ESP-IDF** (Espressif's official SDK for ESP32
chips) and runs as a set of **FreeRTOS** tasks. `app_main()` initializes **NVS**
(non-volatile flash key/value storage, used by the BLE stack), the GPIO8 status
LED, UART0 and the **NimBLE GATT server** (the BLE stack and its attribute
database exposing the BLE-MIDI service), then starts the tasks that handle the
bridge. `app_main()` returns once the tasks are running; the bridge is event-
and task-driven.

A few terms:

- **ESP-IDF** — Espressif's SDK: build system, drivers, FreeRTOS integration and
  libraries for ESP32 chips.
- **FreeRTOS** — the real-time operating system kernel used by ESP-IDF; tasks
  are independent threads scheduled by priority.
- **NVS** — Non-Volatile Storage, a small key/value store in flash.
- **NimBLE** — the lightweight BLE host stack used by ESP-IDF.
- **GATT** — the BLE attribute database; the NimBLE GATT server exposes the
  BLE-MIDI service and characteristic so a central can read, write and receive
  notifications.

The tasks are:

- **UART RX task** (priority 10): reads bytes from UART0 RX (GPIO20), handles
  the bootloader command and parses the MIDI stream for the BLE side.
- **NimBLE host task**: runs the BLE stack and GATT server, receives writes to
  the BLE-MIDI characteristic and sends notifications.
- **LED task**: pulses the GPIO8 LED on MIDI activity.

Data flow:

```
 BLE central (iPad)              ESP32-C3 SuperMini                STM32H7
        |                                |                            |
        | write BLE-MIDI characteristic  |                            |
        +------------------------------->| NimBLE host task           |
        |                                | decode BLE-MIDI packet     |
        |                                +--- raw MIDI bytes -------->| UART0 TX (GPIO21)
        |                                |                            |
        | notify BLE-MIDI characteristic | UART RX task               |
        |<-------------------------------+ parse MIDI stream <--------+ UART0 RX (GPIO20)
        |                                | encode BLE-MIDI packets    |
```

### BLE -> UART (iPad to STM32)

The NimBLE GATT write callback receives a BLE-MIDI characteristic value. The
decoder skips the BLE-MIDI header and timestampLow bytes, reconstructs the MIDI
messages (channel messages, running status, system common/realtime and SysEx
continuation) and passes the raw MIDI byte stream to `uart_bridge_write()`,
which sends it on UART0 TX (GPIO21) behind a mutex shared with the bootloader
reply. `uart_bridge_write()` is called from the NimBLE host task.

### UART -> BLE (STM32 to iPad)

The UART RX task waits for bytes on GPIO20. It first checks for the bootloader
command (`BOOTLOADER\n`), buffering only bytes that could be a prefix of the
command; on mismatch the held bytes are fed to the MIDI parser. Everything else
is parsed as a raw MIDI stream (running status, channel/system messages, SysEx,
realtime) and encoded into BLE-MIDI packets: a header with the 13-bit
millisecond timestamp high bits, a timestampLow byte before each message, and
up to 20 bytes per notification (the default ATT payload: 23-byte MTU minus
the 3-byte ATT header). Messages are batched into one notification while they
fit; SysEx is split across notifications as needed. Notifications
are sent only when a central is connected and has subscribed; otherwise the
MIDI data is dropped. The LED is pulsed for activity in both directions.

### Bootloader command

The UART RX task detects `BOOTLOADER\n` before MIDI parsing, removes those
bytes from the MIDI stream and resets the chip into the ROM bootloader. See
[Entering the ROM bootloader](#entering-the-rom-bootloader) for the details.

## BLE-MIDI

- Device name: `PreenFM3` (scan response)
- Service UUID: `03B80E5A-EDE8-4B33-A751-6CE34EC4C700`
- Characteristic UUID: `7772E5DB-3868-4112-A1A9-F2669D106BF3`
- Properties: read, write, write without response, notify
- One central connection, no bonding/pairing

On BLE -> UART the BLE-MIDI header/timestamps are stripped; on UART -> BLE the
raw MIDI stream is wrapped into BLE-MIDI packets with timestamps. The UART
side is a raw MIDI byte stream with running status expanded.

On iPad, connect from a BLE-MIDI-capable app's Bluetooth MIDI browser (for
example AUM), not from iPad Settings -> Bluetooth.

## Status LED

The onboard LED on GPIO8 (active low) lights for 20 ms on MIDI activity and
stays lit while MIDI traffic is continuous.

## Entering the ROM bootloader

Send the following ASCII bytes on UART0 (from the STM32):

```
BOOTLOADER\n
```

The ESP32 replies `OK\n`, waits for TX to finish, sets the ROM force-download
flag and resets. It then runs the built-in ROM bootloader on UART0 (GPIO20/21,
115200 baud) and is ready to be flashed.

## Build and flash

ESP-IDF v5.5.x with the `esp32c3` target is required.

```sh
. ~/esp/esp-idf/export.sh
cd esp32-c3-supermini
idf.py set-target esp32c3
idf.py build
```

Flash over USB-C (USB Serial/JTAG):

```sh
idf.py -p /dev/ttyACM0 flash
```

Replace `/dev/ttyACM0` with your actual port (`ls /dev/ttyACM*`; it is often
`/dev/ttyACM1`). On Linux the user needs access to the serial device: add
yourself to `uucp` (Arch) or `dialout` (Debian/Ubuntu) and re-login, or run
`esptool.py` with `sudo` (avoid running `idf.py` with `sudo` so build files are
not owned by root).

Flash over UART0 (GPIO20/21) after the `BOOTLOADER\n` command:

```sh
idf.py -p /dev/ttyUSB0 flash
```

Assumptions: 4 MB flash module.
