#include "usb_audio_tx.h"
#include "main.h"
#include "tusb.h"
#include "usb_audio.h"

#define AUDIO_FRAMES_PER_MS 48
#define AUDIO_TX_BYTES_24   288 /* 48 frames * 2 ch * 3 B */
#define AUDIO_TX_BYTES_16   576 /* 48 frames * 6 ch * 2 B */

static uint8_t audioMode = 1;
static volatile uint8_t captureStreaming;
static volatile uint8_t playbackStreaming;

/* Gap tracking for the diagnostics. Both are re-based when a stream starts, so
   a host pause (alt setting 0 for a while) is not reported as one huge stall. */
static volatile uint32_t pbDrainLastTick = 0;
static volatile uint8_t pbDrainGapStarted = 0;
static volatile uint32_t pbInLastTick = 0;
static volatile uint8_t pbInGapStarted = 0;

static bool mute[CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX + 1];
static uint16_t volume[CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX + 1];
static uint32_t sampFreq;
static uint8_t clkValid;
static audio20_control_range_4_n_t(1) sampleFreqRng;

static int captureChannels(void) {
    return audioMode == 2 ? 6 : 2;
}

static int txBytes(void) {
    return audioMode == 2 ? AUDIO_TX_BYTES_16 : AUDIO_TX_BYTES_24;
}

static int rxFrameBytes(void) {
    return audioMode == 2 ? 4 : 6;
}

void usbAudioInit(int mode) {
    audioMode = (uint8_t)mode;
    usbAudioSetMode(mode);

    sampFreq = CFG_TUD_AUDIO_FUNC_1_SAMPLE_RATE;
    clkValid = 1;
    sampleFreqRng.wNumSubRanges = 1;
    sampleFreqRng.subrange[0].bMin = CFG_TUD_AUDIO_FUNC_1_SAMPLE_RATE;
    sampleFreqRng.subrange[0].bMax = CFG_TUD_AUDIO_FUNC_1_SAMPLE_RATE;
    sampleFreqRng.subrange[0].bRes = 0;
    for (int c = 0; c <= CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX; c++) {
        mute[c] = false;
        volume[c] = 0;
    }
    captureStreaming = 0;
    playbackStreaming = 0;

    usbAudioReset();
    usbAudioPlaybackReset();
}

bool tud_audio_set_req_entity_cb(uint8_t rhport, tusb_control_request_t const* req, uint8_t* buff) {
    (void)rhport;
    uint8_t channelNum = TU_U16_LOW(req->wValue);
    uint8_t ctrlSel = TU_U16_HIGH(req->wValue);
    uint8_t entityID = TU_U16_HIGH(req->wIndex);

    if (req->bRequest != AUDIO20_CS_REQ_CUR || entityID != 0x02 || channelNum > captureChannels()) {
        return false;
    }

    switch (ctrlSel) {
    case AUDIO20_FU_CTRL_MUTE:
        if (req->wLength != sizeof(audio20_control_cur_1_t)) {
            return false;
        }
        mute[channelNum] = ((audio20_control_cur_1_t*)buff)->bCur;
        return true;
    case AUDIO20_FU_CTRL_VOLUME:
        if (req->wLength != sizeof(audio20_control_cur_2_t)) {
            return false;
        }
        volume[channelNum] = (uint16_t)((audio20_control_cur_2_t*)buff)->bCur;
        return true;
    default:
        return false;
    }
}

bool tud_audio_get_req_entity_cb(uint8_t rhport, tusb_control_request_t const* req) {
    uint8_t channelNum = TU_U16_LOW(req->wValue);
    uint8_t ctrlSel = TU_U16_HIGH(req->wValue);
    uint8_t entityID = TU_U16_HIGH(req->wIndex);

    if (entityID == 0x01 && ctrlSel == AUDIO20_TE_CTRL_CONNECTOR) {
        audio20_desc_channel_cluster_t ret = {
            .bNrChannels = (uint8_t)captureChannels(),
            .bmChannelConfig = (audio20_channel_config_t)0,
            .iChannelNames = 0,
        };
        return tud_audio_buffer_and_schedule_control_xfer(rhport, req, &ret, sizeof(ret));
    }

    if (entityID == 0x02 && channelNum <= captureChannels()) {
        switch (ctrlSel) {
        case AUDIO20_FU_CTRL_MUTE:
            return tud_audio_buffer_and_schedule_control_xfer(rhport, req, &mute[channelNum], sizeof(mute[channelNum]));
        case AUDIO20_FU_CTRL_VOLUME:
            switch (req->bRequest) {
            case AUDIO20_CS_REQ_CUR:
                return tud_audio_buffer_and_schedule_control_xfer(rhport, req, &volume[channelNum], sizeof(volume[channelNum]));
            case AUDIO20_CS_REQ_RANGE: {
                audio20_control_range_2_n_t(1) ret;
                ret.wNumSubRanges = 1;
                ret.subrange[0].bMin = -90;
                ret.subrange[0].bMax = 90;
                ret.subrange[0].bRes = 1;
                return tud_audio_buffer_and_schedule_control_xfer(rhport, req, &ret, sizeof(ret));
            }
            default:
                return false;
            }
        default:
            return false;
        }
    }

    if (entityID == 0x04) {
        switch (ctrlSel) {
        case AUDIO20_CS_CTRL_SAM_FREQ:
            switch (req->bRequest) {
            case AUDIO20_CS_REQ_CUR:
                return tud_audio_buffer_and_schedule_control_xfer(rhport, req, &sampFreq, sizeof(sampFreq));
            case AUDIO20_CS_REQ_RANGE:
                return tud_audio_buffer_and_schedule_control_xfer(rhport, req, &sampleFreqRng, sizeof(sampleFreqRng));
            default:
                return false;
            }
        case AUDIO20_CS_CTRL_CLK_VALID:
            return tud_audio_buffer_and_schedule_control_xfer(rhport, req, &clkValid, sizeof(clkValid));
        default:
            return false;
        }
    }

    return false;
}

bool tud_audio_set_itf_cb(uint8_t rhport, tusb_control_request_t const* req) {
    (void)rhport;
    uint8_t itf = (uint8_t)(req->wIndex & 0xFFU);
    uint8_t alt = (uint8_t)(req->wValue & 0xFFU);

    if (itf == 3U) {
        if (alt == 1U) {
            usbAudioReset();
            usbAudioSetStreaming(1);
            captureStreaming = 1;
            pbInLastTick = HAL_GetTick();
            pbInGapStarted = 0;
            usbAudioTask();
        } else {
            captureStreaming = 0;
            usbAudioSetStreaming(0);
        }
    } else if (itf == 4U) {
        if (alt == 1U) {
            // The OUT endpoint is now armed for several packets; start from an
            // empty FIFO so a stale packet cannot make it overrun.
            tud_audio_n_clear_ep_out_ff(0);
            usbAudioPlaybackReset();
            usbAudioSetPlaybackStreaming(1);
            playbackStreaming = 1;
            pbDrainLastTick = HAL_GetTick();
            pbDrainGapStarted = 0;
        } else {
            playbackStreaming = 0;
            usbAudioSetPlaybackStreaming(0);
        }
    }

    return true;
}

static volatile bool pbDrainBusy = false;

static volatile uint32_t pbFifoFull = 0;
static volatile uint32_t pbFifoPeak = 0;
static volatile uint32_t pbDrainGapMaxMs = 0;

static volatile uint32_t pbStatsStartMs = 0;
static volatile uint32_t pbInGapMaxMs = 0;

static volatile uint32_t pbOutPackets = 0;
static volatile uint32_t pbOutGapMaxMs = 0;
static volatile uint32_t pbOutLastTick = 0;
static volatile uint8_t pbOutGapStarted = 0;

/* Called from the OTG ISR after each packet landed in ep_out_ff. Measures the
   worst interval between two host packets: the UAC2 OUT stream is 1 ms, so a
   gap near the playback ring depth means the host stopped sending. */
bool tud_audio_rx_done_isr(uint8_t rhport, uint16_t n_bytes_received, uint8_t func_id, uint8_t ep_out,
                           uint8_t cur_alt_setting) {
    (void)rhport;
    (void)func_id;
    (void)ep_out;
    (void)cur_alt_setting;
    if (n_bytes_received > 0) {
        const uint32_t now = HAL_GetTick();
        if (pbOutGapStarted) {
            const uint32_t gap = now - pbOutLastTick;
            if (gap > pbOutGapMaxMs && gap < 2000u) {
                pbOutGapMaxMs = gap;
            }
        }
        pbOutLastTick = now;
        pbOutGapStarted = 1;
        pbOutPackets++;
    }
    return true;
}

uint32_t usbAudioPlaybackOutPackets(void) {
    return pbOutPackets;
}

/* Wall clock since usbdrops reset, so packet and ISR rates can be turned into
   absolute rates instead of being measured against each other. */
uint32_t usbAudioPlaybackStatsMs(void) {
    return HAL_GetTick() - pbStatsStartMs;
}

/* Worst interval between two capture IN top-ups. The IN FIFO is 6 ms deep, so
   a larger gap means the host saw nothing from us for longer than that and its
   implicit feedback can start throttling the playback stream. */
uint32_t usbAudioPlaybackInGapMaxMs(void) {
    return pbInGapMaxMs;
}

uint32_t usbAudioPlaybackOutGapMaxMs(void) {
    return pbOutGapMaxMs;
}

uint32_t usbAudioPlaybackFifoFull(void) {
    return pbFifoFull;
}

uint32_t usbAudioPlaybackDrainGapMaxMs(void) {
    return pbDrainGapMaxMs;
}

uint32_t usbAudioPlaybackFifoPeakFrames(void) {
    const int frameBytes = rxFrameBytes();
    return pbFifoPeak / (uint32_t)frameBytes;
}

uint32_t usbAudioPlaybackFifoDepthFrames(void) {
    return (uint32_t)CFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ / (uint32_t)rxFrameBytes();
}

void usbAudioPlaybackClearFifoStats(void) {
    pbStatsStartMs = HAL_GetTick();
    pbInGapMaxMs = 0;
    pbInLastTick = HAL_GetTick();
    pbInGapStarted = 0;
    pbFifoFull = 0;
    pbFifoPeak = 0;
    pbDrainGapMaxMs = 0;
    pbDrainLastTick = HAL_GetTick();
    pbDrainGapStarted = 0;
    pbOutPackets = 0;
    pbOutGapMaxMs = 0;
    pbOutLastTick = HAL_GetTick();
    pbOutGapStarted = 0;
}

void usbAudioPlaybackDrain(void) {
    // Called from both the 1 kHz SysTick and the SD wait hook (thread mode).
    // The guard keeps them from touching the TinyUSB FIFO and pbRing at the
    // same time.
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (pbDrainBusy) {
        __set_PRIMASK(primask);
        return;
    }
    pbDrainBusy = true;
    __set_PRIMASK(primask);

    if (!playbackStreaming) {
        pbDrainBusy = false;
        return;
    }

    const int frameBytes = rxFrameBytes();
    uint8_t rx[AUDIO_TX_BYTES_16];
    uint16_t avail = tud_audio_n_available(0);

    /* Worst interval between two drains. The 1 kHz SysTick drains too, so a
       value above ~2 ms means something blocked interrupts or the task. The
       playback ring is USB_AUDIO_RING_FRAMES frames, so a gap beyond that is
       an audible underrun. */
    const uint32_t nowMs = HAL_GetTick();
    if (pbDrainGapStarted) {
        const uint32_t gap = nowMs - pbDrainLastTick;
        if (gap > pbDrainGapMaxMs && gap < 2000u) {
            pbDrainGapMaxMs = gap;
        }
    }
    pbDrainLastTick = nowMs;
    pbDrainGapStarted = 1;
    // The FIFO is overwritable: a backlog at the depth means the oldest audio
    // was already replaced by the ISR, i.e. the stream was spliced.
    if ((uint32_t)avail > pbFifoPeak) {
        pbFifoPeak = (uint32_t)avail;
    }
    if ((uint32_t)avail >= (uint32_t)CFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ) {
        pbFifoFull++;
    }
    uint32_t framesThisCall = 0;
    while (avail >= (uint16_t)frameBytes) {
        uint16_t n = (avail > sizeof(rx)) ? (uint16_t)sizeof(rx) : avail;
        n = (uint16_t)(n - (n % (uint16_t)frameBytes));
        if (n == 0U) {
            break;
        }
        uint16_t got = tud_audio_n_read(0, rx, n);
        if (got < (uint16_t)frameBytes) {
            break;
        }
        usbAudioPlaybackPush(rx, got / frameBytes);
        framesThisCall += got / frameBytes;
        avail = tud_audio_n_available(0);
    }
    usbAudioPlaybackNoteDrain(framesThisCall);
    pbDrainBusy = false;
}

static volatile bool inTaskBusy = false;

void usbAudioTask(void) {
    if (!captureStreaming) {
        return;
    }

    // Called from the main loop, the SD wait hook (thread mode) and now the
    // 1 kHz SysTick, so the IN FIFO keeps being topped up while the main loop
    // is busy loading a preset. The guard keeps two contexts out of the FIFO.
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (inTaskBusy) {
        __set_PRIMASK(primask);
        return;
    }
    inTaskBusy = true;
    __set_PRIMASK(primask);

    const uint32_t nowMs = HAL_GetTick();
    if (pbInGapStarted) {
        const uint32_t gap = nowMs - pbInLastTick;
        if (gap > pbInGapMaxMs && gap < 2000u) {
            pbInGapMaxMs = gap;
        }
    }
    pbInLastTick = nowMs;
    pbInGapStarted = 1;

    const int tx = txBytes();
    tu_fifo_t* ff = tud_audio_n_get_ep_in_ff(0);
    while (ff != NULL && tu_fifo_remaining(ff) >= (uint16_t)tx) {
        uint8_t pkt[AUDIO_TX_BYTES_16];
        usbAudioPullPacked(pkt, AUDIO_FRAMES_PER_MS);
        if (tud_audio_n_write(0, pkt, (uint16_t)tx) != (uint16_t)tx) {
            break;
        }
    }

    inTaskBusy = false;
}
