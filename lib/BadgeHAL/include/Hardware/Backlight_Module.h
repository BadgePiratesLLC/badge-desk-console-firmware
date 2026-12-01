#pragma once
#include <Arduino.h>

// TFT backlight PWM dimming (Nexus 5532d64a desk-console sleep mode).
// Deliberately does NOT include the application's Includes.h umbrella
// header — same rule Screen_Module.h documents: a HAL module that pulls in
// app headers can't be built or reused without dragging the rest of the
// firmware along.
//
// console_main.cpp drives TFT_BL with a plain digitalWrite() during boot
// (Nexus f43f153a's "hold the backlight off across panel init" sequence,
// before LVGL or this module exist yet). begin() is called once that's
// done and takes over the pin via ESP32 LEDC — after that, only this
// module's setPercent() should touch TFT_BL; a stray digitalWrite() would
// fight the PWM peripheral for the pin.
namespace Backlight_Module {

// Attaches LEDC PWM to `pin` and immediately drives it full on (100%).
void begin(uint8_t pin);

// 0-100. 0 is a true full off (duty 0, same end state as the old
// digitalWrite(TFT_BL, LOW)), not just "very dim".
void setPercent(uint8_t percent);
uint8_t getPercent();

} // namespace Backlight_Module
