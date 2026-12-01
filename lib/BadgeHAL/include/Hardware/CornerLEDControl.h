#pragma once

#include <Adafruit_NeoPixel.h>

// Corner status LEDs (D18=SOUTH, D19=WEST) — see HAS_CORNER_LEDS
// in board_config.h and CORNER_LED_PIN/NUM_CORNER_LEDS in pins.h.
void initCornerLEDs();
void setCornerLEDColor(uint16_t n, uint32_t color);
void clearCornerLEDs();
void cycleCornerLEDColors();
