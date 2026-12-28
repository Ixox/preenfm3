#include "record_input.h"

#include "stm32h7xx_hal.h"

/*
 * The ring storage is provided by whichever subsystem wants the input (see
 * recordInputSetRing()). With no ring registered the producers and the readers
 * return immediately, so a build without a consumer spends no RAM on it.
 *
 * Frames are stereo int16, left then right.
 *
 * Size guidance for a consumer: 4096 frames = 16 KiB = 85 ms at 48 kHz.
 * The ring is a stall buffer, not audio latency: it only has to cover the
 * longest main-loop stall while the reader cannot drain it. Measured worst
 * f_write() on a real card was 39 ms, so 85 ms leaves a 2.2x margin; the
 * dropped counter says whether that is still enough on a given card.
 *
 * The frame count must be a power of two: indices use masks, not modulo.
 */

static int16_t* recordInputRing = 0;
static uint32_t recordInputRingFrameCount = 0;
static uint32_t recordInputRingMask = 0;

static volatile uint32_t recordInputWrite = 0;
static volatile uint16_t recordInputPeakSides = 0; // of the louder side
static volatile uint16_t recordInputPeakMono = 0;  // of the two mixed
static volatile uint8_t recordInputAttachedMask = 0;
static volatile uint8_t recordInputSelected = RECORD_INPUT_SOURCE_USB;

struct RecordInputConsumer {
    volatile uint32_t readPos;
    volatile uint32_t dropped;
    volatile uint8_t attached;
};

static struct RecordInputConsumer recordInputConsumers[RECORD_INPUT_CONSUMER_COUNT];
static volatile struct RecordInputBar recordInputBar;

static uint16_t abs16(int16_t v) {
    const int32_t a = v < 0 ? -(int32_t)v : (int32_t)v;
    return (uint16_t)(a > 32767 ? 32767 : a);
}

static void clearPeak(void) {
    recordInputPeakSides = 0;
    recordInputPeakMono = 0;
}

bool recordInputSetRing(int16_t* ring, uint32_t frames) {
    if (ring == 0 || frames == 0 || (frames & (frames - 1u)) != 0) {
        return false;
    }
    /* Boot-time only: no traffic may be in flight while this is called. */
    recordInputRing = ring;
    recordInputRingFrameCount = frames;
    recordInputRingMask = frames - 1u;
    recordInputWrite = 0;
    clearPeak();
    recordInputAttachedMask = 0;
    for (int i = 0; i < RECORD_INPUT_CONSUMER_COUNT; i++) {
        recordInputConsumers[i].readPos = 0;
        recordInputConsumers[i].dropped = 0;
        recordInputConsumers[i].attached = 0;
    }
    return true;
}

bool recordInputWantsUsb(void) {
    return recordInputAttachedMask != 0 && recordInputSelected == RECORD_INPUT_SOURCE_USB;
}

/* The producers are interrupts: none is running when the main loop is here. */
void recordInputSetSource(int source) {
    recordInputSelected = (uint8_t)source;
    for (int i = 0; i < RECORD_INPUT_CONSUMER_COUNT; i++) {
        recordInputConsumers[i].readPos = recordInputWrite;
    }
    clearPeak();
}

int recordInputSource(void) {
    return recordInputSelected;
}

bool recordInputWantsInstrument(int timbre) {
    return recordInputAttachedMask != 0 && recordInputSelected == timbre + 1;
}

bool recordInputWantsMix(void) {
    return recordInputAttachedMask != 0 && recordInputSelected == RECORD_INPUT_SOURCE_MIX;
}

static uint16_t maxPeak(uint16_t peak, int16_t sample) {
    const uint16_t value = abs16(sample);
    return value > peak ? value : peak;
}

static void pushFrames(const int16_t* stereoFrames, uint32_t frames) {
    if (recordInputRing == 0 || recordInputAttachedMask == 0 || stereoFrames == 0 || frames == 0) {
        return;
    }

    uint32_t w = recordInputWrite;
    uint32_t idx = w & (recordInputRingFrameCount - 1u);
    uint16_t peakSides = recordInputPeakSides;
    uint16_t peakMono = recordInputPeakMono;

    for (uint32_t i = 0; i < frames; i++) {
        const int16_t left = stereoFrames[2 * i];
        const int16_t right = stereoFrames[2 * i + 1];
        recordInputRing[2 * idx] = left;
        recordInputRing[2 * idx + 1] = right;
        idx = (idx + 1u) & recordInputRingMask;
        peakSides = maxPeak(maxPeak(peakSides, left), right);
        peakMono = maxPeak(peakMono, recordInputMix(left, right));
    }

    /* Publish all the frames at once: consumers never see a half-written
       block, and the peak is updated once. */
    __DMB();
    recordInputWrite = w + frames;
    recordInputPeakSides = peakSides;
    recordInputPeakMono = peakMono;
}

void recordInputPushUsb(const int16_t* stereoFrames, uint32_t frames) {
    if (recordInputSelected == RECORD_INPUT_SOURCE_USB) {
        pushFrames(stereoFrames, frames);
    }
}

void recordInputPushInstrument(const float* stereo, uint32_t frames) {
    int16_t samples[2 * 32];
    while (frames > 0) {
        const uint32_t n = frames < 32u ? frames : 32u;
        for (uint32_t i = 0; i < 2u * n; i++) {
            const float v = *stereo++ * 32767.0f;
            samples[i] = (int16_t)(v > 32767.0f ? 32767.0f : (v < -32767.0f ? -32767.0f : v));
        }
        pushFrames(samples, n);
        frames -= n;
    }
}

static int16_t mixSample(int32_t a, int32_t b, int32_t c) {
    const int32_t v = ((a >> 8) + (b >> 8) + (c >> 8)) >> 8;
    return (int16_t)(v > 32767 ? 32767 : (v < -32767 ? -32767 : v));
}

void recordInputPushMix(const int32_t* out1, const int32_t* out2, const int32_t* out3, uint32_t frames) {
    int16_t samples[2 * 32];
    uint32_t done = 0;
    while (done < frames) {
        const uint32_t n = frames - done < 32u ? frames - done : 32u;
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t right = 2u * (done + i);
            const uint32_t left = right + 1u;
            samples[2 * i] = mixSample(out1[left], out2[left], out3[left]);
            samples[2 * i + 1] = mixSample(out1[right], out2[right], out3[right]);
        }
        pushFrames(samples, n);
        done += n;
    }
}

void recordInputAttach(int consumer) {
    struct RecordInputConsumer* c;
    if (consumer < 0 || consumer >= RECORD_INPUT_CONSUMER_COUNT || recordInputRing == 0) {
        return;
    }
    c = &recordInputConsumers[consumer];
    c->attached = 0;
    c->readPos = recordInputWrite;
    c->dropped = 0;
    c->attached = 1;
    recordInputAttachedMask |= (uint8_t)(1u << consumer);
}

void recordInputDetach(int consumer) {
    if (consumer < 0 || consumer >= RECORD_INPUT_CONSUMER_COUNT) {
        return;
    }
    recordInputConsumers[consumer].attached = 0;
    recordInputAttachedMask &= (uint8_t)~(1u << consumer);
}

uint32_t recordInputAvailable(int consumer) {
    const struct RecordInputConsumer* c;
    uint32_t avail;
    if (consumer < 0 || consumer >= RECORD_INPUT_CONSUMER_COUNT) {
        return 0;
    }
    c = &recordInputConsumers[consumer];
    if (!c->attached) {
        return 0;
    }
    avail = recordInputWrite - c->readPos;
    if (avail > recordInputRingFrameCount) {
        avail = recordInputRingFrameCount;
    }
    return avail;
}

uint32_t recordInputRead(int consumer, int16_t* dstStereo, uint32_t maxFrames) {
    struct RecordInputConsumer* c;
    uint32_t r;
    uint32_t w;
    uint32_t avail;
    uint32_t n;
    uint32_t idx;
    uint32_t i;

    if (consumer < 0 || consumer >= RECORD_INPUT_CONSUMER_COUNT || dstStereo == 0 || recordInputRing == 0) {
        return 0;
    }
    c = &recordInputConsumers[consumer];
    if (!c->attached) {
        return 0;
    }

    r = c->readPos;
    w = recordInputWrite;
    avail = w - r;

    /* Overrun: drop the oldest frames so the reader resumes near the head. */
    if (avail > recordInputRingFrameCount) {
        const uint32_t skip = avail - recordInputRingFrameCount;
        c->dropped += skip;
        r += skip;
        avail = recordInputRingFrameCount;
    }

    n = (avail < maxFrames) ? avail : maxFrames;
    if (n == 0) {
        return 0;
    }

    /* Claim before copying: the producer may overwrite the oldest frames, never
       the range we are about to read (the copy is far shorter than one wrap). */
    c->readPos = r + n;
    __DMB();

    idx = r & (recordInputRingFrameCount - 1u);
    for (i = 0; i < n; i++) {
        dstStereo[2 * i] = recordInputRing[2 * idx];
        dstStereo[2 * i + 1] = recordInputRing[2 * idx + 1];
        idx = (idx + 1u) & recordInputRingMask;
    }
    return n;
}

uint32_t recordInputReadPosition(int consumer) {
    return consumer < 0 || consumer >= RECORD_INPUT_CONSUMER_COUNT ? 0 : recordInputConsumers[consumer].readPos;
}

void recordInputMarkBar(int bar) {
    recordInputBar.position = recordInputWrite;
    recordInputBar.bar = (uint32_t)bar;
    __DMB();
    recordInputBar.count++;
}

struct RecordInputBar recordInputLastBar(void) {
    struct RecordInputBar last;
    do { /* again if a bar starts meanwhile */
        last.count = recordInputBar.count;
        __DMB();
        last.position = recordInputBar.position;
        last.bar = recordInputBar.bar;
        __DMB();
    } while (last.count != recordInputBar.count);
    return last;
}

uint32_t recordInputDropped(int consumer) {
    if (consumer < 0 || consumer >= RECORD_INPUT_CONSUMER_COUNT) {
        return 0;
    }
    return recordInputConsumers[consumer].dropped;
}

uint16_t recordInputPeak(bool stereo) {
    const uint16_t peak = stereo ? recordInputPeakSides : recordInputPeakMono;
    clearPeak();
    return peak;
}

bool recordInputStreaming(void) {
    static uint32_t lastWrite = 0;
    static uint32_t lastChangeMs = 0;
    const uint32_t now = HAL_GetTick();
    const uint32_t w = recordInputWrite;
    if (w != lastWrite) {
        lastWrite = w;
        lastChangeMs = now;
        return true;
    }
    return (uint32_t)(now - lastChangeMs) < 100u;
}

uint32_t recordInputRingFrames(void) {
    return recordInputRingFrameCount;
}
