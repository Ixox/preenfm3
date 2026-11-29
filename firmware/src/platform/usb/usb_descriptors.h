#ifndef USB_DESCRIPTORS_H
#define USB_DESCRIPTORS_H

#ifdef __cplusplus
extern "C" {
#endif

/* Select the USB descriptor set before tusb_init():
   0 = MIDI + CDC, 1 = MIDI + 2ch 24-bit + CDC, 2 = MIDI + 6out/2in 16-bit + CDC. */
void usbDescriptorsSetMode(int mode);

#ifdef __cplusplus
}
#endif

#endif /* USB_DESCRIPTORS_H */
