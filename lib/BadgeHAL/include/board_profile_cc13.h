// board_profile_cc13.h — what's actually populated on the CC13 badge.
//
// Source: runbooks/design/desk-console-cc13-cc14-cc15-delta.md (Nexus
// 7f4635af) in agent-repo, built from the CC13 BOM, then CORRECTED against
// the CC13 KiCad board (BadgePiratesLLC/CactusCon13 CAD/Project-CC13.kicad_pcb,
// md5 ff7c4a36e2aac7c990325f9b9b403542) in Nexus 81b2e91a:
//   * Touch: J3 (the 14-pin ILI9341V module header) pins 10..13 are
//     IO9 (SCL), IO3 (RST), IO8 (SDA), IO7 (INT) — the same pins pins.h and
//     Screen_Module.cpp use for the FT6336U. The touch IC sits on the plug-in
//     display module, not on the main board, which is why the main-board BOM
//     has no touch line item. HAS_TOUCH was 0 here and touch still worked on
//     a real CC13 only because nothing in the firmware reads HAS_TOUCH:
//     console_main.cpp probes I2C 0x38 at boot and registers the touch
//     input device if the part answers. The flag now says what is true.
//   * Knob: SW10 (RotaryEncoder_Switch) is A=IO40, B=IO48, push=IO20 on this
//     board. pins.h had A=45, which is wrong for CC13 (and GPIO45 is a
//     strapping pin). The CC13 pin numbers are set below and only apply to
//     CC13 builds; CC14/CC15 keep the pins.h defaults.
//
// This is the board the desk console is actually being developed and flashed
// on today ("which we are programming on now"). Before this profile split,
// board_config.h hardcoded CC15's map (HAS_BUTTONS 0) onto this hardware,
// which has two live nav buttons — Nexus ef0a4116.
#pragma once

#define BOARD_NAME "CC13"

#define HAS_STATUS_LED     1  // single NeoPixel, GPIO21
#define HAS_NEOPIXEL_STRIP 1  // 9x WS2812B addressable (D9-D17), GPIO18
#define HAS_STATIC_LEDS    1  // 6 discrete LEDs (D3-D8), GPIO13-17,46
#define HAS_TOUCH          1  // FT6336U on the display module: J3 pins 10-13 = IO9/IO3/IO8/IO7
#define HAS_FUEL_GAUGE     1
#define HAS_BUZZER         1  // BZ1, GPIO19
#define HAS_SD             0  // not confirmed in BOM/schematic this session
#define HAS_WIFI           1
#define HAS_CORNER_LEDS    0  // CC15-only chain; no such hardware on CC13

// No LoRa add-on header on CC13 — don't test for it. Static LEDs (13-17) and
// the NeoPixel strip (18) are stuffed here, so those pins are genuinely in
// use, not merely free-but-untested like on CC15.
#define HAS_LORA           0

// SW4=Enter (GPIO38), SW5=Back (GPIO39) — live buttons on this board.
#define HAS_BUTTONS        1

// Rotary knob SW10: A=IO40, B=IO48, push=IO20 (Project-CC13.kicad_pcb).
// The knob is NOT fitted on today's boards. With nothing soldered, the encoder
// inputs float and would read as random turns/pushes, so it is OFF by default.
// A build for a board that really has the knob fitted adds
// -D CC13_KNOB_FITTED to its build_flags.
#define ENCODER_PIN_A      40
#define ENCODER_PIN_B      48
#define ENCODER_BUTTON_PIN 20
#ifdef CC13_KNOB_FITTED
#define HAS_ROTARY_ENCODER 1
#else
#define HAS_ROTARY_ENCODER 0
#endif
