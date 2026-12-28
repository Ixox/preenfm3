#ifndef RECORD_INPUT_H
#define RECORD_INPUT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Input of the recorder: the USB sound of the computer, one instrument or their mix.
 *
 * Only the selected source writes: usbAudioPlaybackPush() (SysTick context, 48 kHz) or
 * Synth (audio interrupt, PREENFM_FREQUENCY).
 * Frames are stored as STEREO int16, left then right, in an overwrite-oldest ring.
 * Every consumer has its own cursor, so several readers can share the stream without stealing each other's frames.
 */

/* ---- Sources ------------------------------------------------------------- */

/* USB, 1..6 for an instrument, or all of them. */
#define RECORD_INPUT_SOURCE_USB 0
#define RECORD_INPUT_SOURCE_MIX 7

/* True when a consumer wants the USB sound: lets the USB producer skip filling
   its staging buffer entirely. */
bool recordInputWantsUsb(void);
/* Append `frames` stereo frames (48 kHz, int16) in one go. The caller fills a
   staging buffer and commits it once per USB packet. */
void recordInputPushUsb(const int16_t* stereoFrames, uint32_t frames);

/* Is `timbre` (0..5) the source, and its stereo block (1.0 = full scale). */
bool recordInputWantsInstrument(int timbre);
void recordInputPushInstrument(const float* stereo, uint32_t frames);

/* Is the mix the source, and the three DAC buffers to add up (right first, 24 bits
   shifted left by 8). */
bool recordInputWantsMix(void);
void recordInputPushMix(const int32_t* out1, const int32_t* out2, const int32_t* out3, uint32_t frames);

/* ---- Bars ---------------------------------------------------------------- */

/* The last bar started by the sequencer. */
struct RecordInputBar {
    uint32_t count;    /* bars since the boot */
    uint32_t position; /* in the stream */
    uint32_t bar;      /* 0..3 */
};
/* Sequencer, before the notes of the bar. */
void recordInputMarkBar(int bar);
/* Main loop only. */
struct RecordInputBar recordInputLastBar(void);

/* ---- Reader -------------------------------------------------------------- */

enum {
    RECORD_INPUT_CONSUMER_RECORDER = 0,
    RECORD_INPUT_CONSUMER_COUNT
};

/*
 * Provide the storage for the ring. Called once at boot by whichever subsystem
 * wants the input, before any audio. With no ring registered the producers and
 * every reader return immediately, so a build without a consumer spends no RAM
 * on it.
 *
 * `frames` is the ring capacity in stereo frames (two int16 each) and must be a power
 * of two.
 * Returns false on an invalid size.
 */
bool recordInputSetRing(int16_t* ring, uint32_t frames);
/* Ring capacity in stereo frames (0 when no ring is registered). */
uint32_t recordInputRingFrames(void);

/* Main loop only. */
void recordInputSetSource(int source);
int recordInputSource(void);

/* Start reading from "now" (main loop only). */
void recordInputAttach(int consumer);
void recordInputDetach(int consumer);

/* Frames currently readable by `consumer`. */
uint32_t recordInputAvailable(int consumer);

/* Copy at most maxFrames stereo frames. Returns the number copied. */
uint32_t recordInputRead(int consumer, int16_t* dstStereo, uint32_t maxFrames);

/* Position in the stream of the next frame that `consumer` reads. */
uint32_t recordInputReadPosition(int consumer);

/* Frames lost by `consumer` since attach (ring overrun). */
uint32_t recordInputDropped(int consumer);

/* Left and right mixed to mono. */
static inline int16_t recordInputMix(int16_t left, int16_t right) {
    return (int16_t)(((int32_t)left + (int32_t)right) / 2);
}

/* Peak (0..32767) since the last call, for the input meter: of the louder side, or of
   the two mixed. Main loop only. */
uint16_t recordInputPeak(bool stereo);

/* True if frames arrived recently (main loop only). */
bool recordInputStreaming(void);

#ifdef __cplusplus
}
#endif

#endif
