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

/* Frames lost because the playback ring was full (host audio dropped for the
   DAC path). Cleared by usbAudioPlaybackReset() or explicitly. */
uint32_t usbAudioPlaybackDropped(void);
void usbAudioPlaybackClearDropped(void);
/* Times the SAI ISR found the playback ring empty and inserted silence. */
uint32_t usbAudioPlaybackUnderruns(void);
/* Worst playback ring fill seen at the start of a block, and the servo target
   (USB_AUDIO_RING_FRAMES / 2). Compare the two: a minimum close to 0 means the
   ring had no margin when a host packet was late. */
uint32_t usbAudioPlaybackFillMin(void);
uint32_t usbAudioPlaybackFillTarget(void);
/* Worst time between the last host frame and an underrun, in ms. Large means
   the host stopped delivering; 1-2 ms means data was flowing and the consumer
   outpaced the producer. */
uint32_t usbAudioPlaybackUnderGapMaxMs(void);
/* Times the playback ring was reset (host alt-setting change). */
uint32_t usbAudioPlaybackResetCount(void);

/* Drain statistics: how often the 1 kHz drain found data, and how much. */
void usbAudioPlaybackNoteDrain(uint32_t frames);
uint32_t usbAudioPlaybackDrainEmpty(void);
uint32_t usbAudioPlaybackDrainCalls(void);
uint32_t usbAudioPlaybackDrainFrames(void);
/* Longest run of consecutive drains that found no data (~ms without host
   audio). Small means the ring was fed and the consumer outpaced it. */
uint32_t usbAudioPlaybackEmptyRunMax(void);
void usbAudioPlaybackClearStats(void);

#ifdef __cplusplus
}
#endif

#endif
