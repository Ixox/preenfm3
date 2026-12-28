// No LEDs. The simulator uses the real ones (preen_lib/src/leds/leds.cpp).
#include "leds.h"

Leds leds;
Leds::Leds() {}
void Leds::setRgb(bool) {}
void Leds::reset() {}
void Leds::setColor(uint8_t, uint32_t) {}
void Leds::on(uint8_t) {}
void Leds::off(uint8_t) {}
void Leds::flash(uint8_t, uint16_t) {}
void Leds::flash(uint8_t, uint16_t, uint32_t) {}
void Leds::blink(uint8_t, uint16_t) {}
void Leds::rainbow(uint16_t) {}
void Leds::tic() {}
