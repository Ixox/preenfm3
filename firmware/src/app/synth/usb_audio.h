#ifndef USB_AUDIO_H
#define USB_AUDIO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* mode: 0 = off, 1 = 2ch 24-bit duplex (capture sums the DACs, playback to
   DAC1), 2 = 6out/2in 16-bit (6ch capture = DAC1/2/3, 2ch playback to DAC1). */
void usbAudioSetMode(int mode);
int usbAudioGetMode(void);

/* Capture (device -> host): the three DAC buffers are pushed from the SAI
   callbacks, resampled to 48 kHz. In mode 1 the sum is captured; in mode 2
   the three stereo pairs are interleaved into one 6-channel stream. */
void usbAudioPush(const int32_t* w1, const int32_t* w2, const int32_t* w3, int frames);
/* Pop 48 kHz frames and pack them (2ch 24-bit in mode 1, 6ch 16-bit in mode 2). */
void usbAudioPullPacked(uint8_t* dst, int frames);
/* Clear the ring and the resampler (call before starting the stream). */
void usbAudioReset(void);
/* When off, usbAudioPush() returns immediately. */
void usbAudioSetStreaming(int on);

/* Playback (host -> device): 2ch 48 kHz frames pushed from the USB task,
   resampled to 47916 Hz and pulled by the SAI callback. */
void usbAudioPlaybackReset(void);
void usbAudioSetPlaybackStreaming(int on);
void usbAudioPlaybackPush(const uint8_t* src, int frames);
/* Produce 47916 Hz left-justified int32 stereo frames (silence on underrun). */
void usbAudioPlaybackPull(int32_t* dst, int frames);

#ifdef __cplusplus
}
#endif

#endif
