// Clock, random generator and SD profiler.
#include "sd_profiler.h"
#include "stm32h7xx_hal.h"

extern "C" {
TIM_TypeDef fakeTim1;
uint32_t SystemCoreClock = 480000000;
RNG_HandleTypeDef hrng;
static USART_TypeDef fakeUsart1;
UART_HandleTypeDef huart1 = {&fakeUsart1};
DMA2D_HandleTypeDef hdma2d;

static uint32_t tickMs = 1;
static uint32_t rngState = 0x12345678u;

uint32_t HAL_GetTick(void) {
    return tickMs;
}
void HAL_Delay(uint32_t ms) {
    tickMs += ms;
}
void fakeSetTick(uint32_t ms) {
    if ((int32_t)(ms - tickMs) > 0) {
        tickMs = ms;
    }
}
HAL_StatusTypeDef HAL_RNG_GenerateRandomNumber(RNG_HandleTypeDef*, uint32_t* random32bit) {
    rngState ^= rngState << 13;
    rngState ^= rngState >> 17;
    rngState ^= rngState << 5;
    *random32bit = rngState;
    return HAL_OK;
}

SdProfStamp sdProfStart(void) {
    SdProfStamp stamp = {0, 0};
    return stamp;
}
void sdProfEnd(int, SdProfStamp) {}
}
