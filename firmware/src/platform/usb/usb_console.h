#ifndef USB_CONSOLE_H
#define USB_CONSOLE_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void usbConsoleInit(void);
void usbConsoleTask(void);
bool usbConsoleHoldScreen(void);

#ifdef __cplusplus
}
#endif

#endif /* USB_CONSOLE_H */