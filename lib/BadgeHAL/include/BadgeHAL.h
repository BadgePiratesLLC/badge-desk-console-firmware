// BadgeHAL.h — the single header a badge application should need.
//
// WHY THIS EXISTS
//
// Kevin, 2026-08-01: "How do we clean up the code to make it a Module that
// others can develop games but not mess up the QA code?"
//
// The alternative was to hand each game developer the whole firmware and let
// them edit main.cpp. That fails quietly and permanently: the moment someone
// edits the shared entry point, their firmware and the QA firmware fork, and we
// can never again QA a board with the code that shipped on it. The QA self-test
// had already drifted this way once - it was testing three blocks of hardware
// this prototype does not have, and none of the three parts most likely to be
// wrong.
//
// So the hardware lives here, behind one header, and the application lives in
// src/. Game code includes BadgeHAL.h and never sees the QA code, because the
// QA code is not in its build.
//
// WHAT BELONGS IN HERE
//
// Board peripherals, and the facts about the board itself. Screen, touch, LEDs,
// encoder, the pin map, and which parts are populated.
//
// WHAT DOES NOT
//
// Networking, the BadgePirates registration API, OTA, the schedule, menus. Those
// are policy and product, not hardware - they change per badge, per conference,
// per year. They stay in src/. If you find yourself wanting to add WiFi here,
// what you actually want is a service in the application layer.
//
// A useful test: could this compile and run on a bare board with no BadgePirates
// backend, no conference, and no menus? If not, it does not belong in the HAL.

#pragma once

#include <Arduino.h>

// --- The board itself -------------------------------------------------------
#include "board_config.h"   // HAS_TOUCH, HAS_FUEL_GAUGE, ... — what is populated
#include "pins.h"           // GPIO assignments

// --- Peripherals ------------------------------------------------------------
#include "Hardware/Screen_Module.h"        // TFT + FT6336U capacitive touch
#include "Hardware/Status_LED.h"           // single NeoPixel status indicator
#include "Hardware/NeoPixelControl.h"      // NeoPixel strip (see HAS_NEOPIXEL_STRIP)
#include "Hardware/CornerLEDControl.h"     // corner LED chain (see HAS_CORNER_LEDS)
#include "Hardware/RotaryEncoder_Module.h" // see HAS_ROTARY_ENCODER

// --- Notes for application authors ------------------------------------------
//
// CHECK board_config.h BEFORE DRIVING ANYTHING. Boards are stuffed differently.
// The CC15 prototype has no NeoPixel strip, no rotary encoder, no static LEDs
// and no ENTER/BACK buttons - code that assumes them will appear to work and
// silently do nothing. Guard with the HAS_* flags rather than assuming, and
// your game will run unchanged on the next board revision.
//
// TOUCH COORDINATES ARE NOT SCREEN COORDINATES. Screen_Module_GetTouch()
// returns the panel's native portrait space (240x320) while the display runs
// rotated 270 degrees in landscape (320x240). LVGL applies the rotation to its
// own input events, so LVGL widgets Just Work - but raw hit-testing against raw
// TFT drawing will land nowhere near where you drew. Prefer LVGL for anything
// interactive.
