// USB: nothing connected, everything sent is dropped.
#include "usb_audio_tx.h"
#include "usb_console.h"
#include "usb_glue.h"
#include "usb_midi.h"

extern "C" {
void usbMidiQueue(const uint8_t*, uint32_t) {}
void usbMidiTask(void) {}
void usbMidiPump(void) {}
void usbTask(void) {}
bool usbConsoleHoldScreen(void) { return false; }
}
