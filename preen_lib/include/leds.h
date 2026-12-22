#pragma once

#include <stdint.h>

#define NUMBER_OF_LEDS 6
// Maximum level of a color channel (the driver limits the brightness)
#define LEDS_MAX_LEVEL 32

/*
 * Leds: the 6 LEDs of the control board.
 *
 * LED numbers, seen from the front:   1 2 3
 *                                     4 5 6
 *
 * What it does:
 * - Keeps the state of each LED: a color and a mode (off, on, blink).
 * - A flash replaces the color of a LED while it lasts, then the LED goes back to its
 *   state. A flash never changes the state. One flash per LED: the last call wins.
 * - A rainbow animation can be started. The states set while it plays are kept, and shown after it.
 * - Does not know about other animations. Progress bars, beats, pages... belong to the caller.
 * - Sends the colors to the RGB LEDs, or lights the simple LED, by itself.
 *
 * Colors:
 * - 0xRRGGBB, each channel is a level from 0 to 32 (LEDS_MAX_LEVEL).
 * - Yellow at half brightness: 0x101000. Green at maximum: 0x002000.
 *
 * How to use it:
 * - Use the global object `leds`.
 * - Call leds.setRgb() once, from the "Rgb leds" setting.
 * - Call leds.reset() once, then leds.tic() every 1 ms.
 * - Set the color of a LED, then turn it on or blink it. Flash it when needed.
 *
 * Good to know:
 * - LED numbers go from 1 to 6. Any other number is ignored.
 * - Methods only write variables. They can be called from an interrupt.
 * - Simple LED (RGB off): it is lit by blinks and flashes only, not by a steady on().
 *   Use isRgb() to show something different on it.
 *
 * Example:
 *   leds.setColor(1, 0x000020);       // LED 1 blue
 *   leds.blink(1, 2000);              // short flash every 2 s
 *   leds.flash(3, 100, 0x002000);     // LED 3 is green for 100 ms, then back to its state
 */
class Leds {
  public:
    Leds();

    // Chooses RGB LEDs or the simple LED. Call it with the "Rgb leds" setting.
    void setRgb(bool rgb);

    // Returns true if the RGB LEDs are selected.
    bool isRgb() const {
        return rgbWanted_;
    }

    /*
     * Turns all LEDs off, with a white color at maximum level. Stops the flashes.
     * The LED pin is not touched until the first call.
     */
    void reset();

    // Color of a LED, 0xRRGGBB with levels from 0 to 32. It applies when the LED is lit.
    void setColor(uint8_t led, uint32_t color);

    // Lights a LED until off() is called.
    void on(uint8_t led);

    // Turns a LED off. It also stops blink().
    void off(uint8_t led);

    // Flash of ms milliseconds, with the color of the LED even when it is off.
    void flash(uint8_t led, uint16_t ms);

    /*
     * Flash of ms milliseconds in color. It replaces the color of the LED, whatever its state.
     * Then the LED goes back to its state. A flash already running is replaced.
     */
    void flash(uint8_t led, uint16_t ms, uint32_t color);

    /*
     * Short flash (30 ms) every period milliseconds, with no other call needed.
     * Calling it again with the same period does not restart the cycle.
     */
    void blink(uint8_t led, uint16_t period);

    /*
     * Plays a rainbow on the RGB LEDs for ms milliseconds, then shows the states again.
     * Calls to setColor(), on(), off() and blink() during the animation are kept and shown after it.
     * Flashes during the animation are dropped. Does nothing with the simple LED.
     */
    void rainbow(uint16_t ms);

    // Updates the LEDs. Call it every 1 ms.
    void tic();

  private:
    enum LedMode : uint8_t { LEDMODE_OFF, LEDMODE_ON, LEDMODE_BLINK };

    struct Led {
        volatile uint32_t color;
        volatile uint8_t mode;
        volatile uint16_t period;
        uint16_t timer;
        volatile uint32_t flashColor;
        volatile uint16_t flashMs;
    };

    static void initLed(Led& led);
    static uint32_t rainbowColor(uint32_t elapsed, uint32_t total);
    bool rgbTic(const uint32_t* levels);

    Led leds_[NUMBER_OF_LEDS];
    volatile bool started_;
    volatile bool rgbWanted_;
    volatile uint16_t rainbowMs_;
    uint16_t rainbowTotalMs_;

    // Only used by rgbTic()
    uint32_t sentColors_[NUMBER_OF_LEDS];
    uint32_t sinceSendMs_;
    bool rgbActive_;
};

extern Leds leds;
