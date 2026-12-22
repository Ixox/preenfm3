#include "leds.h"

#include "stm32h7xx_hal.h"
#include "preenfm3_pins.h"
#include "leds_rgb.h"

static_assert(NUMBER_OF_LEDS == NUMBER_OF_RGB_LEDS, "LED count");

#define BLINK_ON_MS       30
#define RGB_MIN_PERIOD_MS 20
#define RGB_REFRESH_MS    1000

Leds leds;

Leds::Leds() : started_(false), rgbWanted_(false), rainbowMs_(0), rainbowTotalMs_(0), sinceSendMs_(0), rgbActive_(false) {
    for (int k = 0; k < NUMBER_OF_LEDS; k++) {
        initLed(leds_[k]);
        sentColors_[k] = 0;
    }
}

void Leds::initLed(Led& led) {
    led.color = 0x202020;
    led.mode = LEDMODE_OFF;
    led.period = 0;
    led.timer = 0;
    led.flashColor = 0;
    led.flashMs = 0;
}

void Leds::setRgb(bool rgb) {
    rgbWanted_ = rgb;
}

void Leds::reset() {
    for (int k = 0; k < NUMBER_OF_LEDS; k++) {
        initLed(leds_[k]);
    }
    started_ = true;
}

void Leds::setColor(uint8_t led, uint32_t color) {
    if (led >= 1 && led <= NUMBER_OF_LEDS) {
        leds_[led - 1].color = color;
    }
}

void Leds::on(uint8_t led) {
    if (led >= 1 && led <= NUMBER_OF_LEDS) {
        leds_[led - 1].mode = LEDMODE_ON;
    }
}

void Leds::off(uint8_t led) {
    if (led >= 1 && led <= NUMBER_OF_LEDS) {
        leds_[led - 1].mode = LEDMODE_OFF;
    }
}

void Leds::flash(uint8_t led, uint16_t ms) {
    if (led >= 1 && led <= NUMBER_OF_LEDS) {
        flash(led, ms, leds_[led - 1].color);
    }
}

void Leds::flash(uint8_t led, uint16_t ms, uint32_t color) {
    if (led < 1 || led > NUMBER_OF_LEDS) {
        return;
    }
    Led& l = leds_[led - 1];
    // Color first: the interrupt can call it while tic() runs
    l.flashColor = color;
    l.flashMs = ms;
}

void Leds::blink(uint8_t led, uint16_t period) {
    if (led < 1 || led > NUMBER_OF_LEDS) {
        return;
    }
    Led& l = leds_[led - 1];
    if (l.mode == LEDMODE_BLINK && l.period == period) {
        return;
    }
    l.timer = 0;
    l.period = period;
    l.mode = LEDMODE_BLINK;
}

void Leds::rainbow(uint16_t ms) {
    if (!rgbWanted_) {
        return;
    }
    rainbowTotalMs_ = ms;
    rainbowMs_ = ms;
}

// Same color on every LED. The hue turns once per second. The level rises then falls.
uint32_t Leds::rainbowColor(uint32_t elapsed, uint32_t total) {
    uint32_t half = total / 2 > 0 ? total / 2 : 1;
    uint32_t env = elapsed < half ? elapsed : total - elapsed;
    uint32_t v = 24 * env / half;
    uint32_t hue = (elapsed * 360 / 1000) % 360;
    uint32_t f = hue % 60;
    uint32_t up = v * f / 60;
    uint32_t down = v * (60 - f) / 60;
    uint32_t r, g, b;
    switch (hue / 60) {
    case 0: r = v;    g = up;   b = 0;    break;
    case 1: r = down; g = v;    b = 0;    break;
    case 2: r = 0;    g = v;    b = up;   break;
    case 3: r = 0;    g = down; b = v;    break;
    case 4: r = up;   g = 0;    b = v;    break;
    default: r = v;   g = 0;    b = down; break;
    }
    return (r << 16) | (g << 8) | b;
}

// levels: 0xRRGGBB of each LED, in LED number order. Returns false when the LED is a simple one.
bool Leds::rgbTic(const uint32_t* levels) {
    // Chain position of LED 1 to 6, see leds_rgb.h
    static const uint8_t ledChain[NUMBER_OF_LEDS] = {4, 2, 3, 5, 0, 1};

    if (!rgbActive_) {
        if (!rgbWanted_) {
            return false;
        }
        ledsRgbStart();
        rgbActive_ = true;
        // First frame after RGB_MIN_PERIOD_MS
        sinceSendMs_ = RGB_REFRESH_MS - RGB_MIN_PERIOD_MS;
    }

    if (++sinceSendMs_ < RGB_MIN_PERIOD_MS) {
        return true;
    }

    // Chain order. Everything stays black when RGB is being switched off.
    uint32_t colors[NUMBER_OF_LEDS] = {0};
    if (rgbWanted_) {
        for (int k = 0; k < NUMBER_OF_LEDS; k++) {
            colors[ledChain[k]] = levels[k];
        }
    }

    bool changed = false;
    for (int k = 0; k < NUMBER_OF_LEDS; k++) {
        changed |= colors[k] != sentColors_[k];
    }

    if (changed || sinceSendMs_ >= RGB_REFRESH_MS) {
        ledsRgbSend(colors);
        for (int k = 0; k < NUMBER_OF_LEDS; k++) {
            sentColors_[k] = colors[k];
        }
        sinceSendMs_ = 0;
    } else if (!rgbWanted_) {
        // The LEDs keep their last colour: leave only once they are off
        ledsRgbStop();
        rgbActive_ = false;
        return false;
    }
    return true;
}

void Leds::tic() {
    if (!started_) {
        return;
    }

    uint32_t levels[NUMBER_OF_LEDS];
    // The simple LED follows blinks and flashes, not a steady on()
    bool simpleLit = false;

    for (int k = 0; k < NUMBER_OF_LEDS; k++) {
        Led& l = leds_[k];
        bool stateLit = false;

        switch (l.mode) {
        case LEDMODE_OFF:
            break;
        case LEDMODE_ON:
            stateLit = true;
            break;
        case LEDMODE_BLINK:
            stateLit = l.timer < BLINK_ON_MS;
            simpleLit |= stateLit;
            l.timer = l.timer + 1;
            if (l.timer >= l.period) {
                l.timer = 0;
            }
            break;
        }

        // A flash replaces the state of the LED while it lasts
        uint32_t color = stateLit ? l.color : 0;
        if (rainbowMs_ > 0) {
            l.flashMs = 0;
        }
        if (l.flashMs > 0) {
            color = l.flashColor;
            l.flashMs = l.flashMs - 1;
            simpleLit = true;
        }

        uint32_t level = 0;
        for (int shift = 0; shift <= 16; shift += 8) {
            uint32_t channel = (color >> shift) & 0xff;
            if (channel > LEDS_MAX_LEVEL) {
                channel = LEDS_MAX_LEVEL;
            }
            level |= channel << shift;
        }
        levels[k] = level;
    }

    if (rainbowMs_ > 0 && rgbWanted_) {
        uint32_t elapsed = rainbowTotalMs_ - rainbowMs_;
        uint32_t color = rainbowColor(elapsed, rainbowTotalMs_);
        for (int k = 0; k < NUMBER_OF_LEDS; k++) {
            levels[k] = color;
        }
    }
    if (rainbowMs_ > 0) {
        rainbowMs_ = rainbowMs_ - 1;
    }

    if (rgbTic(levels)) {
        return;
    }

    HAL_GPIO_WritePin(LED_CONTROL_GPIO_Port, LED_CONTROL_Pin, simpleLit ? GPIO_PIN_SET : GPIO_PIN_RESET);
}
