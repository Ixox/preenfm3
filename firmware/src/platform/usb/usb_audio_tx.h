#ifndef USB_AUDIO_TX_H
#define USB_AUDIO_TX_H

#ifdef __cplusplus
extern "C" {
#endif

/* Initialise the UAC2 control state for the selected mode:
   0 = off, 1 = 2ch 24-bit duplex, 2 = 6out/2in 16-bit (one duplex function). */
void usbAudioInit(int mode);

/* Feed the UAC2 capture endpoint from the usb_audio ring (main loop). */
void usbAudioTask(void);

/* Drain the UAC2 playback FIFO into the usb_audio ring. Called from the
   1 kHz SysTick so UI/main-loop stalls cannot starve the OUT FIFO. */
void usbAudioPlaybackDrain(void);

#ifdef __cplusplus
}
#endif

#endif /* USB_AUDIO_TX_H */