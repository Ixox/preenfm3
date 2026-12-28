// Host replacement for the STM32 HAL: only what the application code uses.
#ifndef FAKE_STM32H7XX_HAL_H_
#define FAKE_STM32H7XX_HAL_H_

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Registers that start something when they are written. In C++ they call a
 * function of the simulator (simulator/sim_hardware.cpp); the tests never
 * write them.
 */
#ifdef __cplusplus
extern "C++" { // some files include this header from an extern "C" block
template <void (*onWrite)(void* reg, uint32_t value)> struct FakeRegister {
    uint32_t value;
    operator uint32_t() const { return value; }
    void operator=(uint32_t v) { value = v; onWrite(this, v); }
    void operator|=(uint32_t v) { *this = value | v; }
    void operator&=(uint32_t v) { *this = value & v; }
};
void fakeDma2dStart(void* cr, uint32_t value);
void fakeDma2dLoadClut(void* pfccr, uint32_t value);
void fakeGpioWrite(void* bsrr, uint32_t value);
typedef FakeRegister<fakeDma2dStart> FakeDma2dCr;
typedef FakeRegister<fakeDma2dLoadClut> FakeDma2dPfccr;
typedef FakeRegister<fakeGpioWrite> FakeGpioBsrr;
}
#else
typedef uint32_t FakeDma2dCr;
typedef uint32_t FakeDma2dPfccr;
typedef uint32_t FakeGpioBsrr;
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define __IO       volatile
#define __weak     __attribute__((weak))
#define UNUSED(x)  ((void)(x))

typedef enum { HAL_OK = 0, HAL_ERROR, HAL_BUSY, HAL_TIMEOUT } HAL_StatusTypeDef;
typedef enum { GPIO_PIN_RESET = 0, GPIO_PIN_SET } GPIO_PinState;
typedef enum { DISABLE = 0, ENABLE = 1 } FunctionalState;

typedef struct { FakeGpioBsrr BSRR; uint32_t IDR; } GPIO_TypeDef;
typedef struct { __IO uint32_t reg; } SPI_TypeDef;
typedef struct {
    FakeDma2dCr CR;
    FakeDma2dPfccr FGPFCCR, BGPFCCR;
    uint32_t FGMAR, FGOR, FGCOLR, FGCMAR, BGMAR, BGOR, BGCOLR, BGCMAR, OCOLR, OMAR, OOR, NLR;
} DMA2D_TypeDef;
typedef struct { __IO uint32_t CCR1, CCR2, CCR3, CCR4; } TIM_TypeDef;
typedef struct { uint32_t unused; } GPIO_InitTypeDef;
typedef struct { SPI_TypeDef* Instance; } SPI_HandleTypeDef;
typedef struct { DMA2D_TypeDef* Instance; } DMA2D_HandleTypeDef;
typedef struct { uint32_t unused; } RNG_HandleTypeDef;
typedef struct { __IO uint32_t CR1, ISR, ICR, RDR, TDR; } USART_TypeDef;
typedef struct { USART_TypeDef* Instance; } UART_HandleTypeDef;
typedef struct { uint32_t unused; } SAI_HandleTypeDef;
typedef struct { uint32_t unused; } TIM_HandleTypeDef;

extern TIM_TypeDef fakeTim1;
#define TIM1 (&fakeTim1)

extern uint32_t SystemCoreClock;

// Virtual clock: it only moves with the rendered audio and HAL_Delay().
uint32_t HAL_GetTick(void);
void HAL_Delay(uint32_t ms);
void fakeSetTick(uint32_t ms);

// Seeded generator, the same sequence on every run.
#define RNG_FLAG_DRDY 1u
#define __HAL_RNG_GET_FLAG(handle, flag) (1)
HAL_StatusTypeDef HAL_RNG_GenerateRandomNumber(RNG_HandleTypeDef* hrng, uint32_t* random32bit);

#define SET_BIT(reg, bit)              ((reg) |= (bit))
#define CLEAR_BIT(reg, bit)            ((reg) &= ~(bit))
#define READ_BIT(reg, bit)             ((reg) & (bit))
#define WRITE_REG(reg, val)            ((reg) = (val))
#define MODIFY_REG(reg, clear, set)    ((reg) = (((reg) & ~(clear)) | (set)))
#define POSITION_VAL(val)              (__builtin_ctz(val))

#define USART_CR1_TXEIE_TXFNFIE (1u << 7)
#define USART_ISR_ORE           (1u << 3)
#define USART_ISR_RXNE_RXFNE    (1u << 5)
#define USART_ISR_TXE_TXFNF     (1u << 7)
#define USART_ICR_ORECF         (1u << 3)

#define GPIO_PIN_1 0x0002u
extern GPIO_TypeDef fakeGpioB;
#define GPIOB (&fakeGpioB)
void HAL_GPIO_WritePin(GPIO_TypeDef* port, uint16_t pin, GPIO_PinState state);

HAL_StatusTypeDef HAL_SPI_Transmit_DMA(SPI_HandleTypeDef* hspi, uint8_t* data, uint16_t size);
HAL_StatusTypeDef HAL_SAI_Transmit_DMA(SAI_HandleTypeDef* hsai, uint8_t* data, uint16_t size);
#define TIM_CHANNEL_2 4u
HAL_StatusTypeDef HAL_TIM_PWM_Start(TIM_HandleTypeDef* htim, uint32_t channel);

// Same values as the ST headers.
#define DMA2D_CR_START         0x1u
#define DMA2D_CR_MODE          0x70000u
#define DMA2D_M2M_PFC          0x10000u
#define DMA2D_M2M_BLEND        0x20000u
#define DMA2D_R2M              0x30000u
#define DMA2D_FGOR_LO          0xFFFFu
#define DMA2D_OOR_LO           0xFFFFu
#define DMA2D_NLR_NL           0xFFFFu
#define DMA2D_NLR_PL           0x3FFF0000u
#define DMA2D_FGPFCCR_CM       0xFu
#define DMA2D_FGPFCCR_CCM      0x10u
#define DMA2D_FGPFCCR_CCM_Pos  4u
#define DMA2D_FGPFCCR_START    0x20u
#define DMA2D_FGPFCCR_CS       0xFF00u
#define DMA2D_FGPFCCR_CS_Pos   8u
#define DMA2D_BGPFCCR_CM       0xFu
#define DMA2D_BGPFCCR_CCM      0x10u
#define DMA2D_BGPFCCR_CCM_Pos  4u
#define DMA2D_BGPFCCR_START    0x20u
#define DMA2D_BGPFCCR_CS       0xFF00u
#define DMA2D_BGPFCCR_CS_Pos   8u
#define DMA2D_INPUT_L8         0x5u
#define DMA2D_INPUT_L4         0x8u
#define DMA2D_INPUT_A8         0x9u
#define DMA2D_INPUT_A4         0xAu
#define DMA2D_CCM_ARGB8888     0x0u

// The USAT instruction: saturates to [0, 2^bits - 1].
static inline uint32_t __USAT(int32_t value, uint32_t bits) {
    const int32_t max = (int32_t)((1u << bits) - 1);
    return (uint32_t)(value < 0 ? 0 : (value > max ? max : value));
}

static inline void __disable_irq(void) {}
static inline void __enable_irq(void) {}
static inline uint32_t __get_PRIMASK(void) { return 0; }
static inline void __set_PRIMASK(uint32_t primask) { (void)primask; }
static inline uint32_t __get_IPSR(void) { return 0; }
static inline void __DSB(void) {}
static inline void __DMB(void) {}
static inline void __ISB(void) {}
static inline void SCB_CleanDCache_by_Addr(uint32_t* addr, int32_t size) { (void)addr; (void)size; }
static inline void SCB_InvalidateDCache_by_Addr(uint32_t* addr, int32_t size) { (void)addr; (void)size; }

#ifdef __cplusplus
}
#endif

#endif
