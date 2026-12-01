// board_config.h — which hardware is actually populated on the board under test.
//
// The QA firmware is shared across boards that are stuffed differently. Rather
// than delete tests for parts a given prototype happens to lack (and then have
// to write them again for the next build), each block of hardware gets a flag.
// Absent hardware reports SKIP in the self-test, never FAIL — so a clean run
// means "everything present works", not "everything I remembered to check".
//
// CC15 prototype, 2026-08-01 (Kevin): no NeoPixel strip, no rotary encoder,
// no 6 static LEDs. Status LED, touch screen, MAX17048, buzzer, SD all present.
#pragma once

#define BOARD_NAME "CC15-proto"

#define HAS_STATUS_LED     1  // single NeoPixel on GPIO21
#define HAS_NEOPIXEL_STRIP 0  // 6-pixel strip on GPIO18 — not stuffed
#define HAS_STATIC_LEDS    0  // 6 discrete LEDs on GPIO13-17,46 — not stuffed
#define HAS_ROTARY_ENCODER 0  // GPIO45/48/20 — not stuffed
#define HAS_TOUCH          1  // FT6336U on the GPIO8/9 I2C bus
#define HAS_FUEL_GAUGE     1  // MAX17048 on the same I2C bus
#define HAS_BUZZER         1  // GPIO19
#define HAS_SD             1  // SPI on GPIO35/36/37/47
#define HAS_WIFI           1
#define HAS_CORNER_LEDS    0  // 2-LED WS2812 chain (D18/D19) on GPIO1 —
                               // production PCB rev; D20/East LED dropped
                               // (Nexus 00868ace); not yet stuffed on any
                               // assembled board

// LoRa satellite add-on (RFM95/SX1276) on the 1x08 breakout. Optional — most
// badges will not have it. Set to 1 to *test* for it; the test still reports
// SKIP (never FAIL) when no module answers, so leaving this on is harmless.
//
// Requires HAS_STATIC_LEDS 0 and HAS_NEOPIXEL_STRIP 0 — those share GPIO13-18.
#define HAS_LORA           1
// There are NO user-input buttons on this board, and the firmware's naming is
// misleading about why.
//
// pins.h maps BUTTON_ENTER_PIN 38 / BUTTON_BACK_PIN 39, but the two TL3342
// switches actually fitted (SW1, SW2 in the PCB) are BOOT and RESET — hardware
// functions wired to IO0 and EN, not GPIOs any firmware can read. So GPIO 38/39
// are unconnected: the QA prompts to "press enter" could never have been
// answered, no matter how the board was stuffed.
//
// Do not "fix" this by setting it back to 1. The buttons you can see on the
// board are the ones that flash it, not ones the application can use.
//
// Knock-on: the boot-time QA gate holds ENTER at power-on, so that entry path is
// unreachable here — System > Self Test or the serial trigger are the only ways in.
#define HAS_BUTTONS        0  // GPIO38/39 unconnected; SW1=BOOT, SW2=RESET
