#ifndef USB_AUDIO_INPUT_H
#define USB_AUDIO_INPUT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Generic tap on the USB host -> device audio stream.
 *
 * The producer is usbAudioPlaybackPush() (SysTick context). Frames are stored
 * as 48 kHz MONO int16 in an overwrite-oldest ring: the host stream is stereo,
 * the producer downmixes it before storing. Every consumer has its own cursor,
 * so several readers can share the stream without stealing each other's frames.
 */

enum {
    USB_INPUT_CONSUMER_RECORDER = 0,
    USB_INPUT_CONSUMER_COUNT
};

/*
 * Provide the storage for the tap ring. Called once at boot by whichever
 * subsystem wants the tap, before any USB audio traffic. With no ring
 * registered the producer and every reader return immediately, so a build
 * without a consumer spends no RAM on the tap.
 *
 * `frames` is the ring capacity in mono frames and must be a power of two.
 * Returns false on an invalid size.
 */
bool usbInputSetRing(int16_t* ring, uint32_t frames);

/* True when at least one consumer is attached: lets the producer skip filling
   its staging buffer entirely. */
bool usbInputHasConsumers(void);

/* Producer: append `frames` mono frames (48 kHz, int16) in one go. The caller
   fills a staging buffer and commits it once per USB packet. */
void usbInputPushFrames(const int16_t* monoFrames, uint32_t frames);

/* Start reading from "now" (main loop only). */
void usbInputAttach(int consumer);
void usbInputDetach(int consumer);

/* Frames currently readable by `consumer`. */
uint32_t usbInputAvailable(int consumer);

/* Copy at most maxFrames mono frames. Returns the number copied. */
uint32_t usbInputRead(int consumer, int16_t* dstMono, uint32_t maxFrames);

/* Frames lost by `consumer` since attach (ring overrun). */
uint32_t usbInputDropped(int consumer);

/* Decaying peak (0..32767) for the input meter. Main loop only. */
uint16_t usbInputPeak(void);

/* True if frames arrived recently (main loop only). */
bool usbInputStreaming(void);

/* Ring capacity in mono frames (0 when no ring is registered). */
uint32_t usbInputRingFrames(void);

#ifdef __cplusplus
}
#endif

#endif
