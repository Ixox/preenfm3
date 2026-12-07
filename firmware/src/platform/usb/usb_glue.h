#ifndef USB_GLUE_H
#define USB_GLUE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Board bring-up (PA11/PA12, OTG FS clock, IRQ) + tusb_init().
   mode selects the USB descriptor set at boot: 0 MIDI + CDC, 1 MIDI + 2ch
   24-bit + CDC, 2 MIDI + 6out/2in 16-bit + CDC (applied at boot, a reboot is
   required to change it). */
void usbInit(int mode);
/* Call from the main loop: runs tud_task() and the class glue. */
void usbTask(void);

/* Diagnostic counters: how often the main loop ran usbTask(), and how often the
   SD driver serviced USB events/MIDI from its busy-wait loops. Audio is not
   part of that service any more; SysTick owns both UAC2 FIFOs. */
uint32_t usbTaskCallCount(void);
uint32_t usbSdWaitHookCallCount(void);
void usbResetCallCounters(void);

#ifdef __cplusplus
}
#endif

#endif /* USB_GLUE_H */