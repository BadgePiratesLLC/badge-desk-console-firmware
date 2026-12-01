#include "Hardware/Backlight_Module.h"

namespace Backlight_Module {

namespace {
// No other module in this HAL touches LEDC (NeoPixelControl/CornerLEDControl
// drive their LEDs by other means) — channel 0 is free, picked arbitrarily.
constexpr int kChannel = 0;
constexpr int kFreqHz = 5000;
constexpr int kResolutionBits = 8; // duty 0-255
uint8_t currentPercent = 100;
} // namespace

void begin(uint8_t pin) {
    ledcSetup(kChannel, kFreqHz, kResolutionBits);
    ledcAttachPin(pin, kChannel);
    setPercent(100);
}

void setPercent(uint8_t percent) {
    if (percent > 100) percent = 100;
    currentPercent = percent;
    ledcWrite(kChannel, (uint32_t)percent * 255 / 100);
}

uint8_t getPercent() { return currentPercent; }

} // namespace Backlight_Module
