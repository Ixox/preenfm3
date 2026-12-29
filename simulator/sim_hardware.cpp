#include "sim_hardware.h"

#include <algorithm>
#include <cstring>

#include "MidiDecoder.h"
#include "TftDisplay.h"
#include "ili9341.h"
#include "leds_rgb.h"
#include "preenfm3lib.h"
#include "stm32h7xx_hal.h"
#include "usb_audio_tx.h"
#include "usb_console.h"
#include "usb_glue.h"
#include "usb_midi.h"

extern RingBuffer<uint8_t, SYSEX_BUFFER_SIZE> usartBufferIn;
extern RingBuffer<uint8_t, 64> usartBufferOut;
extern SynthState synthState;
extern DMA2D_HandleTypeDef hdma2d;

extern "C" {
void preenfm3Tic();
void preenfm3Loop();
void HAL_SAI_TxHalfCpltCallback(SAI_HandleTypeDef* hsai);
void HAL_SAI_TxCpltCallback(SAI_HandleTypeDef* hsai);
void HAL_SPI_TxCpltCallback(SPI_HandleTypeDef* hspi);
}

// ---------------------------------------------------------------------------
// DMA2D: drawing in the frame buffer. Only the modes used by TftDisplay.cpp.
// ---------------------------------------------------------------------------

static DMA2D_TypeDef dma2d;

struct Argb {
    uint32_t a, r, g, b;
};

static Argb splitColor(uint32_t c, uint32_t alpha) {
    const Argb color = {alpha, (c >> 16) & 0xff, (c >> 8) & 0xff, c & 0xff};
    return color;
}

static Argb readPixel(uint32_t mode, uint32_t address, uint32_t index, uint32_t color, uint32_t clut) {
    const uint8_t* data = (const uint8_t*)address;
    const uint32_t* colors = (const uint32_t*)clut;
    const uint32_t nibble = mode == DMA2D_INPUT_A4 || mode == DMA2D_INPUT_L4 ? (data[index / 2] >> ((index & 1) * 4)) & 0xf : 0;
    switch (mode) {
    case DMA2D_INPUT_A4:
        return splitColor(color, nibble * 17);
    case DMA2D_INPUT_L4:
        return splitColor(colors[nibble], colors[nibble] >> 24);
    case DMA2D_INPUT_A8:
        return splitColor(color, data[index]);
    default: // DMA2D_INPUT_L8
        return splitColor(colors[data[index]], colors[data[index]] >> 24);
    }
}

static uint32_t blend(uint32_t fg, uint32_t fgAlpha, uint32_t bg, uint32_t bgAlpha) {
    const uint32_t both = fgAlpha * bgAlpha / 255;
    const uint32_t alpha = fgAlpha + bgAlpha - both;
    return alpha == 0 ? 0 : (fg * fgAlpha + bg * bgAlpha - bg * both) / alpha;
}

void fakeDma2dStart(void* cr, uint32_t value) {
    if ((value & DMA2D_CR_START) == 0) {
        return;
    }
    const uint32_t mode = value & DMA2D_CR_MODE;
    const uint32_t lines = dma2d.NLR & DMA2D_NLR_NL;
    const uint32_t width = (dma2d.NLR & DMA2D_NLR_PL) >> 16;
    const uint32_t fgMode = dma2d.FGPFCCR & DMA2D_FGPFCCR_CM;
    const uint32_t bgMode = dma2d.BGPFCCR & DMA2D_BGPFCCR_CM;
    uint16_t* out = (uint16_t*)dma2d.OMAR;

    for (uint32_t y = 0; y < lines; y++) {
        for (uint32_t x = 0; x < width; x++) {
            if (mode == DMA2D_R2M) {
                *out++ = (uint16_t)dma2d.OCOLR;
                continue;
            }
            Argb pixel = readPixel(fgMode, dma2d.FGMAR, y * (width + dma2d.FGOR) + x, dma2d.FGCOLR, dma2d.FGCMAR);
            if (mode == DMA2D_M2M_BLEND) {
                const Argb bg = readPixel(bgMode, dma2d.BGMAR, y * (width + dma2d.BGOR) + x, dma2d.BGCOLR, dma2d.BGCMAR);
                pixel.r = blend(pixel.r, pixel.a, bg.r, bg.a);
                pixel.g = blend(pixel.g, pixel.a, bg.g, bg.a);
                pixel.b = blend(pixel.b, pixel.a, bg.b, bg.a);
            }
            *out++ = (uint16_t)(((pixel.r >> 3) << 11) | ((pixel.g >> 2) << 5) | (pixel.b >> 3));
        }
        out += dma2d.OOR;
    }
    ((FakeDma2dCr*)cr)->value &= ~DMA2D_CR_START;
}

// The color tables are read from the memory of the synth: loading is instant.
void fakeDma2dLoadClut(void* pfccr, uint32_t) {
    ((FakeDma2dPfccr*)pfccr)->value &= ~DMA2D_FGPFCCR_START;
}

// ---------------------------------------------------------------------------
// Screen: it only changes when the firmware sends it a band.
// ---------------------------------------------------------------------------

static uint16_t screen[TFT_WIDTH * TFT_HEIGHT];
static uint32_t windowY;
static bool spiBusy;

SPI_HandleTypeDef hspi1;

extern "C" {
void ILI9341_Init(void) {}

HAL_StatusTypeDef ILI9341_SetAddressWindow(uint16_t y0, uint16_t) {
    windowY = y0;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_SPI_Transmit_DMA(SPI_HandleTypeDef*, uint8_t* data, uint16_t size) {
    for (uint32_t i = 0; i < size / 2u && windowY * TFT_WIDTH + i < TFT_WIDTH * TFT_HEIGHT; i++) {
        screen[windowY * TFT_WIDTH + i] = (uint16_t)((data[i * 2] << 8) | data[i * 2 + 1]);
    }
    spiBusy = true;
    return HAL_OK;
}
}

const uint16_t* simScreen() {
    return screen;
}

// ---------------------------------------------------------------------------
// Buttons and encoders: the chain of 74HC165 read by Encoders::getRegisterBits()
// ---------------------------------------------------------------------------

static GPIO_TypeDef portLoad, portClock, portData, portOther;

GPIO_TypeDef* HC165_LOAD_GPIO_Port = &portLoad;
GPIO_TypeDef* HC165_CLK_GPIO_Port = &portClock;
GPIO_TypeDef* HC165_DATA_GPIO_Port = &portData;
GPIO_TypeDef* TFT_CS_GPIO_Port = &portOther;
GPIO_TypeDef* TFT_DC_GPIO_Port = &portOther;
GPIO_TypeDef* LED_TEST_GPIO_Port = &portOther;
int HC165_LOAD_Pin = 1;
int HC165_CLK_Pin = 1;
int HC165_DATA_Pin = 1;
int TFT_CS_Pin = 1;
int TFT_DC_Pin = 1;
int LED_TEST_Pin = 1;
extern "C" {
GPIO_TypeDef fakeGpioB;
}

// Same wiring as in Encoders::Encoders().
static const uint8_t encoderPins[NUMBER_OF_ENCODERS][2] = {{17, 18}, {15, 16}, {9, 10}, {20, 19}, {14, 13}, {12, 11}};
static const uint8_t buttonPins[NUMBER_OF_BUTTONS_MAX] = {23, 21, 4, 24, 3, 2, 22, 5, 6, 7, 8, 1, 32, 31, 30, 28, 27, 29, 26};

// Closed contacts of an encoder that turns to the right, one step after the other.
static const uint8_t contacts[4] = {0, 1, 3, 2};

struct EncoderShaft {
    int position; // index in contacts
    int notches;  // still to do
    int steps;    // left in the current notch
    int direction;
    int pause;
};
static EncoderShaft shafts[NUMBER_OF_ENCODERS];
static bool buttonDown[NUMBER_OF_BUTTONS_MAX];
static uint32_t shiftRegister;
static int shiftIndex;

static void moveShaft(EncoderShaft& shaft) {
    if (shaft.pause > 0) {
        shaft.pause--;
        return;
    }
    if (shaft.steps == 0) {
        if (shaft.notches == 0) {
            return;
        }
        // The "Encoders" setting: 12 or 24 pulses (bit 0), reversed or not
        // (bit 1). Behave as the encoder that matches it.
        const int type = (int)synthState.fullState_.midiConfigValue[MIDICONFIG_ENCODER];
        shaft.direction = shaft.notches > 0 ? 1 : -1;
        shaft.notches -= shaft.direction;
        if ((type & 2) != 0) {
            shaft.direction = -shaft.direction;
        }
        if ((type & 1) != 0) {
            shaft.steps = 4;
        } else {
            shaft.steps = 2;
        }
    }
    shaft.position = (shaft.position + shaft.direction) & 3;
    if (--shaft.steps == 0) {
        // A calm hand: no acceleration, unless many notches are waiting.
        shaft.pause = abs(shaft.notches) > 5 ? 3 : 15;
    }
}

static void latchInputs() {
    shiftRegister = 0xffffffffu;
    for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
        moveShaft(shafts[e]);
        for (int c = 0; c < 2; c++) {
            if (contacts[shafts[e].position] & (1 << c)) {
                shiftRegister &= ~(1u << (encoderPins[e][c] - 1));
            }
        }
    }
    for (int b = 0; b < NUMBER_OF_BUTTONS_MAX; b++) {
        if (buttonDown[b]) {
            shiftRegister &= ~(1u << (buttonPins[b] - 1));
        }
    }
}

void fakeGpioWrite(void* bsrr, uint32_t value) {
    if (value != 1) { // act when the pin goes up
        return;
    }
    if (bsrr == &portLoad.BSRR) {
        latchInputs();
        shiftIndex = 0;
    } else if (bsrr == &portClock.BSRR) {
        shiftIndex++;
    } else {
        return;
    }
    portData.IDR = shiftIndex < 32 ? (shiftRegister >> shiftIndex) & 1 : 0;
}

void simSetButton(int button, bool down) {
    buttonDown[button] = down;
}

void simTurnEncoder(int encoder, int notches) {
    int& waiting = shafts[encoder].notches;
    waiting = std::max(-200, std::min(200, waiting + notches));
}

bool simEncodersMoving() {
    for (int e = 0; e < NUMBER_OF_ENCODERS; e++) {
        if (shafts[e].notches != 0 || shafts[e].steps != 0 || shafts[e].pause != 0) {
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// LEDs
// ---------------------------------------------------------------------------

static uint32_t ledColors[kLedCount];

extern "C" {
void ledsRgbStart(void) {}
void ledsRgbStop(void) {
    memset(ledColors, 0, sizeof(ledColors));
}
void ledsRgbSend(const uint32_t* colors) {
    // Position of each LED in the chain, see leds_rgb.h.
    static const int chain[kLedCount] = {5, 3, 4, 6, 1, 2};
    for (int l = 0; l < kLedCount; l++) {
        ledColors[l] = colors[chain[l] - 1];
    }
}
// Board without RGB LEDs: a single LED, shown as the first one.
void HAL_GPIO_WritePin(GPIO_TypeDef*, uint16_t, GPIO_PinState state) {
    ledColors[0] = state == GPIO_PIN_SET ? 0x202020 : 0;
}
}

uint32_t simLedColor(int led) {
    return ledColors[led];
}

// ---------------------------------------------------------------------------
// DAC, timers, and what is not simulated
// ---------------------------------------------------------------------------

extern "C" {
SAI_HandleTypeDef hsai_BlockA1, hsai_BlockB1, hsai_BlockA2;
TIM_HandleTypeDef htim1;
}
static int32_t* dacBuffers[3];
static int dacCount;
static bool secondHalf;
static double msToRun;

extern "C" {
HAL_StatusTypeDef HAL_SAI_Transmit_DMA(SAI_HandleTypeDef*, uint8_t* data, uint16_t) {
    dacBuffers[dacCount++] = (int32_t*)data;
    return HAL_OK;
}
HAL_StatusTypeDef HAL_TIM_PWM_Start(TIM_HandleTypeDef*, uint32_t) {
    return HAL_OK;
}
uint32_t preenfm3LibInitSD() {
    return 0;
}
void sdProfInit(void) {}

void usbInit(int) {}
void usbTask(void) {}
void usbAudioTask(void) {}
void usbAudioPlaybackDrain(void) {}
void usbMidiQueue(const uint8_t*, uint32_t) {}
void usbMidiTask(void) {}
void usbMidiPump(void) {}
void usbConsoleInit(void) {}
bool usbConsoleHoldScreen(void) {
    return false;
}
}

void simHardwareInit() {
    hdma2d.Instance = &dma2d;
}

void simRunBlock(std::vector<float>& audio) {
    if (secondHalf) {
        HAL_SAI_TxCpltCallback(&hsai_BlockA1);
    } else {
        HAL_SAI_TxHalfCpltCallback(&hsai_BlockA1);
    }
    const int offset = secondHalf ? BLOCK_SIZE * 2 : 0;
    for (int i = 0; i < BLOCK_SIZE * 2; i++) {
        double sum = 0;
        for (int b = 0; b < dacCount; b++) {
            sum += dacBuffers[b][offset + i];
        }
        audio.push_back((float)std::max(-1.0, std::min(1.0, sum / 2147483648.0)));
    }
    secondHalf = !secondHalf;

    msToRun += BLOCK_SIZE * 1000.0 / PREENFM_FREQUENCY;
    while (msToRun >= 1.0) {
        msToRun -= 1.0;
        fakeSetTick(HAL_GetTick() + 1);
        preenfm3Tic();
        if (spiBusy) {
            spiBusy = false;
            HAL_SPI_TxCpltCallback(&hspi1);
        }
        // The device does many turns per millisecond.
        for (int turn = 0; turn < 4; turn++) {
            preenfm3Loop();
        }
    }
}

// ---------------------------------------------------------------------------
// MIDI: the DIN connectors
// ---------------------------------------------------------------------------

void simMidiIn(const uint8_t* bytes, int count) {
    for (int i = 0; i < count && !usartBufferIn.isFull(); i++) {
        usartBufferIn.insert(bytes[i]);
    }
}

std::vector<uint8_t> simMidiOut() {
    std::vector<uint8_t> bytes;
    while (usartBufferOut.getCount() > 0) {
        bytes.push_back(usartBufferOut.remove());
    }
    return bytes;
}
