#include "leds_rgb.h"

#include "stm32h7xx_hal.h"
#include "preenfm3_pins.h"

#define BIT_RATE       800000
// Maximum level of a channel: about 30 mA for 6 white LEDs
#define MAX_BRIGHTNESS 32
#define BITS_PER_LED   24
// One empty slot before the data, and two after it to keep the line low
#define FRAME_SIZE     (1 + NUMBER_OF_RGB_LEDS * BITS_PER_LED + 2)

static TIM_HandleTypeDef htim3;
static DMA_HandleTypeDef hdmaTim3Up;

// Duty cycle of each bit. Not cached, and DMA1 can read it.
__attribute__((section(".ram_d2c"))) static uint16_t frame[FRAME_SIZE];

static uint16_t bit0;
static uint16_t bit1;

void ledsRgbStart(void) {
    __HAL_RCC_TIM3_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();

    // The timers of APB1 run at twice the bus clock
    uint32_t period = HAL_RCC_GetPCLK1Freq() * 2 / BIT_RATE;
    // High during 0.3 us for a 0, 0.8 us for a 1
    bit0 = period * 24 / 100;
    bit1 = period * 64 / 100;

    htim3.Instance = TIM3;
    htim3.Init.Prescaler = 0;
    htim3.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim3.Init.Period = period - 1;
    htim3.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    htim3.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    HAL_TIM_PWM_Init(&htim3);

    TIM_OC_InitTypeDef channel = {0};
    channel.OCMode = TIM_OCMODE_PWM1;
    channel.Pulse = 0;
    channel.OCPolarity = TIM_OCPOLARITY_HIGH;
    channel.OCFastMode = TIM_OCFAST_DISABLE;
    HAL_TIM_PWM_ConfigChannel(&htim3, &channel, TIM_CHANNEL_4);

    // DMA1 streams 0-2 are the DACs. No interrupt.
    hdmaTim3Up.Instance = DMA1_Stream3;
    hdmaTim3Up.Init.Request = DMA_REQUEST_TIM3_UP;
    hdmaTim3Up.Init.Direction = DMA_MEMORY_TO_PERIPH;
    hdmaTim3Up.Init.PeriphInc = DMA_PINC_DISABLE;
    hdmaTim3Up.Init.MemInc = DMA_MINC_ENABLE;
    hdmaTim3Up.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    hdmaTim3Up.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
    hdmaTim3Up.Init.Mode = DMA_NORMAL;
    hdmaTim3Up.Init.Priority = DMA_PRIORITY_LOW;
    hdmaTim3Up.Init.FIFOMode = DMA_FIFOMODE_DISABLE;
    HAL_DMA_Init(&hdmaTim3Up);
    DMA1_Stream3->PAR = (uint32_t)&TIM3->CCR4;
    DMA1_Stream3->M0AR = (uint32_t)frame;

    __HAL_TIM_ENABLE_DMA(&htim3, TIM_DMA_UPDATE);
    HAL_TIM_PWM_Start(&htim3, TIM_CHANNEL_4);

    GPIO_InitTypeDef pin = {0};
    pin.Pin = LED_CONTROL_Pin;
    pin.Mode = GPIO_MODE_AF_PP;
    pin.Pull = GPIO_NOPULL;
    pin.Speed = GPIO_SPEED_FREQ_LOW;
    pin.Alternate = GPIO_AF2_TIM3;
    HAL_GPIO_Init(LED_CONTROL_GPIO_Port, &pin);
}

void ledsRgbStop(void) {
    HAL_GPIO_WritePin(LED_CONTROL_GPIO_Port, LED_CONTROL_Pin, GPIO_PIN_RESET);

    GPIO_InitTypeDef pin = {0};
    pin.Pin = LED_CONTROL_Pin;
    pin.Mode = GPIO_MODE_OUTPUT_PP;
    pin.Pull = GPIO_NOPULL;
    pin.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(LED_CONTROL_GPIO_Port, &pin);

    __HAL_TIM_DISABLE_DMA(&htim3, TIM_DMA_UPDATE);
    HAL_TIM_PWM_Stop(&htim3, TIM_CHANNEL_4);
    __HAL_RCC_TIM3_CLK_DISABLE();
}

static uint32_t clampLevel(uint32_t level) {
    return level > MAX_BRIGHTNESS ? MAX_BRIGHTNESS : level;
}

void ledsRgbSend(const uint32_t* colors) {
    // Previous frame not finished
    if (DMA1_Stream3->CR & DMA_SxCR_EN) {
        return;
    }

    uint16_t* slot = frame;
    *slot++ = 0;
    for (int led = 0; led < NUMBER_OF_RGB_LEDS; led++) {
        uint32_t red = clampLevel((colors[led] >> 16) & 0xff);
        uint32_t green = clampLevel((colors[led] >> 8) & 0xff);
        uint32_t blue = clampLevel(colors[led] & 0xff);
        // The LEDs expect green first, high bit first
        uint32_t grb = (green << 16) | (red << 8) | blue;
        for (int bit = BITS_PER_LED - 1; bit >= 0; bit--) {
            *slot++ = ((grb >> bit) & 1) ? bit1 : bit0;
        }
    }
    *slot++ = 0;
    *slot++ = 0;
    __DSB();

    DMA1->LIFCR = DMA_LIFCR_CTCIF3 | DMA_LIFCR_CHTIF3 | DMA_LIFCR_CTEIF3 | DMA_LIFCR_CDMEIF3 | DMA_LIFCR_CFEIF3;
    DMA1_Stream3->NDTR = FRAME_SIZE;
    DMA1_Stream3->CR |= DMA_SxCR_EN;
}
