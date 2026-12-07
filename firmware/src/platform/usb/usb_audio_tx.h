#ifndef USB_AUDIO_TX_H
#define USB_AUDIO_TX_H

#include <stdint.h>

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

/* OUT FIFO overflow diagnostics. The FIFO is overwritable, so an overflow
   silently replaces the oldest audio instead of dropping the newest packet.
   usbAudioPlaybackFifoFull() counts the drain calls that found it full (not
   the frames lost); usbAudioPlaybackFifoPeakFrames() is the worst backlog seen
   at drain entry, to compare with usbAudioPlaybackFifoDepthFrames(). */
uint32_t usbAudioPlaybackFifoFull(void);
uint32_t usbAudioPlaybackFifoPeakFrames(void);
uint32_t usbAudioPlaybackFifoDepthFrames(void);

/* Worst interval, in ms, between two drains that actually moved data. The
   1 kHz SysTick drains too, so this is normally 1-2 ms; anything above the
   playback ring depth is an audible underrun and points at blocked interrupts
   rather than at a starved consumer. */
uint32_t usbAudioPlaybackDrainGapMaxMs(void);

/* Worst interval, in ms, between two audio packets received from the host, and
   how many were received. The UAC2 OUT stream is one packet per millisecond,
   so a gap close to the playback ring depth means the host stopped sending
   rather than the firmware failing to drain. */
uint32_t usbAudioPlaybackOutGapMaxMs(void);
uint32_t usbAudioPlaybackOutPackets(void);
/* Wall clock since usbdrops reset, and worst gap between capture IN top-ups
   (the IN FIFO is 6 ms deep). */
uint32_t usbAudioPlaybackStatsMs(void);
uint32_t usbAudioPlaybackInGapMaxMs(void);

void usbAudioPlaybackClearFifoStats(void);

#ifdef __cplusplus
}
#endif

#endif /* USB_AUDIO_TX_H */