#include "usb_audio_input.h"

#include "stm32h7xx_hal.h"

/*
 * The ring storage is provided by whichever subsystem wants the tap (see
 * usbInputSetRing()). With no ring registered the producer and the readers
 * return immediately, so a build without a consumer spends no RAM on it.
 *
 * Frames are 48 kHz mono int16; the producer downmixes the stereo host stream.
 *
 * Size guidance for a consumer: 4096 mono frames = 8 KiB = 85 ms at 48 kHz.
 * The ring is a stall buffer, not audio latency: it only has to cover the
 * longest main-loop stall while the reader cannot drain it. Measured worst
 * f_write() on a real card was 39 ms, so 85 ms leaves a 2.2x margin; the
 * dropped counter says whether that is still enough on a given card.
 *
 * The frame count must be a power of two: indices use masks, not modulo.
 */

static int16_t* usbInputRing = 0;
static uint32_t usbInputRingFrameCount = 0;
static uint32_t usbInputRingMask = 0;

static volatile uint32_t usbInputWrite = 0;
static volatile uint16_t usbInputPeakValue = 0;
static volatile uint8_t usbInputAttachedMask = 0;

struct UsbInputConsumer {
    volatile uint32_t readPos;
    volatile uint32_t dropped;
    volatile uint8_t attached;
};

static struct UsbInputConsumer usbInputConsumers[USB_INPUT_CONSUMER_COUNT];

static uint16_t abs16(int16_t v) {
    return (uint16_t)(v < 0 ? -(int32_t)v : (int32_t)v);
}

bool usbInputSetRing(int16_t* ring, uint32_t frames) {
    if (ring == 0 || frames == 0 || (frames & (frames - 1u)) != 0) {
        return false;
    }
    /* Boot-time only: no traffic may be in flight while this is called. */
    usbInputRing = ring;
    usbInputRingFrameCount = frames;
    usbInputRingMask = frames - 1u;
    usbInputWrite = 0;
    usbInputPeakValue = 0;
    usbInputAttachedMask = 0;
    for (int i = 0; i < USB_INPUT_CONSUMER_COUNT; i++) {
        usbInputConsumers[i].readPos = 0;
        usbInputConsumers[i].dropped = 0;
        usbInputConsumers[i].attached = 0;
    }
    return true;
}

bool usbInputHasConsumers(void) {
    return usbInputAttachedMask != 0;
}

void usbInputPushFrames(const int16_t* monoFrames, uint32_t frames) {
    if (usbInputRing == 0 || usbInputAttachedMask == 0 || monoFrames == 0 || frames == 0) {
        return;
    }

    uint32_t w = usbInputWrite;
    uint32_t idx = w & (usbInputRingFrameCount - 1u);
    uint16_t peak = usbInputPeakValue;

    for (uint32_t i = 0; i < frames; i++) {
        const int16_t sample = monoFrames[i];
        usbInputRing[idx] = sample;
        idx = (idx + 1u) & usbInputRingMask;
        const uint16_t framePeak = abs16(sample);
        if (framePeak > peak) {
            peak = framePeak;
        }
    }

    /* Publish the whole packet at once: consumers never see a half-written
       packet, and the peak is updated once. */
    __DMB();
    usbInputWrite = w + frames;
    usbInputPeakValue = peak;
}

void usbInputAttach(int consumer) {
    struct UsbInputConsumer* c;
    if (consumer < 0 || consumer >= USB_INPUT_CONSUMER_COUNT || usbInputRing == 0) {
        return;
    }
    c = &usbInputConsumers[consumer];
    c->attached = 0;
    c->readPos = usbInputWrite;
    c->dropped = 0;
    c->attached = 1;
    usbInputAttachedMask |= (uint8_t)(1u << consumer);
}

void usbInputDetach(int consumer) {
    if (consumer < 0 || consumer >= USB_INPUT_CONSUMER_COUNT) {
        return;
    }
    usbInputConsumers[consumer].attached = 0;
    usbInputAttachedMask &= (uint8_t)~(1u << consumer);
}

uint32_t usbInputAvailable(int consumer) {
    const struct UsbInputConsumer* c;
    uint32_t avail;
    if (consumer < 0 || consumer >= USB_INPUT_CONSUMER_COUNT) {
        return 0;
    }
    c = &usbInputConsumers[consumer];
    if (!c->attached) {
        return 0;
    }
    avail = usbInputWrite - c->readPos;
    if (avail > usbInputRingFrameCount) {
        avail = usbInputRingFrameCount;
    }
    return avail;
}

uint32_t usbInputRead(int consumer, int16_t* dstMono, uint32_t maxFrames) {
    struct UsbInputConsumer* c;
    uint32_t r;
    uint32_t w;
    uint32_t avail;
    uint32_t n;
    uint32_t idx;
    uint32_t i;

    if (consumer < 0 || consumer >= USB_INPUT_CONSUMER_COUNT || dstMono == 0 || usbInputRing == 0) {
        return 0;
    }
    c = &usbInputConsumers[consumer];
    if (!c->attached) {
        return 0;
    }

    r = c->readPos;
    w = usbInputWrite;
    avail = w - r;

    /* Overrun: drop the oldest frames so the reader resumes near the head. */
    if (avail > usbInputRingFrameCount) {
        const uint32_t skip = avail - usbInputRingFrameCount;
        c->dropped += skip;
        r += skip;
        avail = usbInputRingFrameCount;
    }

    n = (avail < maxFrames) ? avail : maxFrames;
    if (n == 0) {
        return 0;
    }

    /* Claim before copying: the producer may overwrite the oldest frames, never
       the range we are about to read (the copy is far shorter than one wrap). */
    c->readPos = r + n;
    __DMB();

    idx = r & (usbInputRingFrameCount - 1u);
    for (i = 0; i < n; i++) {
        dstMono[i] = usbInputRing[idx];
        idx = (idx + 1u) & usbInputRingMask;
    }
    return n;
}

uint32_t usbInputDropped(int consumer) {
    if (consumer < 0 || consumer >= USB_INPUT_CONSUMER_COUNT) {
        return 0;
    }
    return usbInputConsumers[consumer].dropped;
}

uint16_t usbInputPeak(void) {
    const uint16_t peak = usbInputPeakValue;
    usbInputPeakValue = (uint16_t)(peak >> 1);
    return peak;
}

bool usbInputStreaming(void) {
    static uint32_t lastWrite = 0;
    static uint32_t lastChangeMs = 0;
    const uint32_t now = HAL_GetTick();
    const uint32_t w = usbInputWrite;
    if (w != lastWrite) {
        lastWrite = w;
        lastChangeMs = now;
        return true;
    }
    return (uint32_t)(now - lastChangeMs) < 100u;
}

uint32_t usbInputRingFrames(void) {
    return usbInputRingFrameCount;
}
