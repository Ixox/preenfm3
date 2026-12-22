/*
 * 6 WS2812 LEDs in a chain on the control board LED pin (PB1).
 * Only used by leds.cpp.
 *
 * LED numbers, as seen from the front:   1 2 3
 *                                        4 5 6
 *
 * Position in the chain (control board v3.5):
 *   LED 1 (top left)      -> 5
 *   LED 2 (top center)    -> 3
 *   LED 3 (top right)     -> 4
 *   LED 4 (bottom left)   -> 6
 *   LED 5 (bottom center) -> 1
 *   LED 6 (bottom right)  -> 2
 * leds.cpp converts LED numbers to chain positions (ledChain[]).
 */

#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NUMBER_OF_RGB_LEDS 6

// Connects PB1 to TIM3
void ledsRgbStart(void);
// PB1 is a simple output again
void ledsRgbStop(void);
// 0xRRGGBB, in the order of the chain. Each channel is a level from 0 to 32:
// a higher value is sent as 32. Returns at once, the DMA does the work.
// Leave at least 1 ms between two calls.
void ledsRgbSend(const uint32_t* colors);

#ifdef __cplusplus
}
#endif
