#include "usb_audio_input.h"

#include "stm32h7xx_hal.h"

/* 8192 stereo frames = 32 KiB = 170 ms at 48 kHz. The ring is a stall buffer:
   it only has to cover the longest main-loop stall while the recorder cannot
   drain it, not the audio latency. The recorder is blocked for the whole
   f_write() (4096 B), and the SD wait hook deliberately does not touch this
   ring, so the depth must exceed that stall.

   Sized from measurement: 1928 writes (~8 MB, 123 s of audio) gave a worst
   f_write() of 39 ms (sdprof, slow=0). 170 ms leaves a 4x margin for a card
   garbage-collection stall. An earlier 115 ms figure could not be reproduced
   and came from a build with different interrupt priorities.

   Must stay a power of two: indices use masks, not modulo. */
#define USB_INPUT_RING_FRAMES 8192

#define USB_INPUT_RING_INTS (USB_INPUT_RING_FRAMES * 2u)
#define USB_INPUT_RING_MASK (USB_INPUT_RING_INTS - 1u)

#define RAM_D1_SECTION __attribute__((section(".ram_d1")))

static int16_t usbInputRing[USB_INPUT_RING_FRAMES * 2] RAM_D1_SECTION __attribute__((aligned(32)));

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

bool usbInputHasConsumers(void) {
    return usbInputAttachedMask != 0;
}

void usbInputPushFrames(const int16_t* interleavedStereo, uint32_t frames) {
    if (usbInputAttachedMask == 0 || interleavedStereo == 0 || frames == 0) {
        return;
    }

    uint32_t w = usbInputWrite;
    uint32_t idx = (w & (USB_INPUT_RING_FRAMES - 1u)) * 2u;
    uint16_t peak = usbInputPeakValue;

    for (uint32_t i = 0; i < frames; i++) {
        const int16_t left = interleavedStereo[2 * i];
        const int16_t right = interleavedStereo[2 * i + 1];
        usbInputRing[idx] = left;
        usbInputRing[idx + 1] = right;
        idx = (idx + 2u) & USB_INPUT_RING_MASK;
        const uint16_t l = abs16(left);
        const uint16_t r = abs16(right);
        const uint16_t framePeak = l > r ? l : r;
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
    if (consumer < 0 || consumer >= USB_INPUT_CONSUMER_COUNT) {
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
    if (avail > USB_INPUT_RING_FRAMES) {
        avail = USB_INPUT_RING_FRAMES;
    }
    return avail;
}

uint32_t usbInputRead(int consumer, int16_t* dstStereo, uint32_t maxFrames) {
    struct UsbInputConsumer* c;
    uint32_t r;
    uint32_t w;
    uint32_t avail;
    uint32_t n;
    uint32_t idx;
    uint32_t i;

    if (consumer < 0 || consumer >= USB_INPUT_CONSUMER_COUNT || dstStereo == 0) {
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
    if (avail > USB_INPUT_RING_FRAMES) {
        const uint32_t skip = avail - USB_INPUT_RING_FRAMES;
        c->dropped += skip;
        r += skip;
        avail = USB_INPUT_RING_FRAMES;
    }

    n = (avail < maxFrames) ? avail : maxFrames;
    if (n == 0) {
        return 0;
    }

    /* Claim before copying: the producer may overwrite the oldest frames, never
       the range we are about to read (the copy is far shorter than one wrap). */
    c->readPos = r + n;
    __DMB();

    idx = (r & (USB_INPUT_RING_FRAMES - 1u)) * 2u;
    for (i = 0; i < n; i++) {
        dstStereo[2 * i] = usbInputRing[idx];
        dstStereo[2 * i + 1] = usbInputRing[idx + 1];
        idx = (idx + 2u) & USB_INPUT_RING_MASK;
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
    return USB_INPUT_RING_FRAMES;
}
