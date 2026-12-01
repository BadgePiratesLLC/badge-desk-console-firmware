#include "Hardware/CornerLEDControl.h"
#include "pins.h"

// Create NeoPixel object for the corner LED chain on GPIO1
Adafruit_NeoPixel cornerLEDs = Adafruit_NeoPixel(NUM_CORNER_LEDS, CORNER_LED_PIN, NEO_GRB + NEO_KHZ800);

void initCornerLEDs() {
    cornerLEDs.begin();
    cornerLEDs.setBrightness(33);
    cornerLEDs.show();
}

void setCornerLEDColor(uint16_t n, uint32_t color) {
    if (n < NUM_CORNER_LEDS) {
        cornerLEDs.setPixelColor(n, color);
        cornerLEDs.show();
    }
}

void clearCornerLEDs() {
    for (uint16_t i = 0; i < NUM_CORNER_LEDS; i++) {
        cornerLEDs.setPixelColor(i, 0);
    }
    cornerLEDs.show();
}

void cycleCornerLEDColors() {
    static uint8_t colorIndex = 0;

    uint32_t colors[] = {
        cornerLEDs.Color(255, 0, 0),
        cornerLEDs.Color(0, 255, 0),
        cornerLEDs.Color(0, 0, 255)
    };
    const uint8_t numColors = sizeof(colors) / sizeof(colors[0]);

    for (uint16_t i = 0; i < NUM_CORNER_LEDS; i++) {
        cornerLEDs.setPixelColor(i, colors[colorIndex]);
    }
    cornerLEDs.show();

    colorIndex = (colorIndex + 1) % numColors;
}
