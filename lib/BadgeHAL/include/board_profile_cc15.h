// board_profile_cc15.h — what's actually populated on the CC15 badge.
//
// Source: runbooks/design/desk-console-cc13-cc14-cc15-delta.md (Nexus
// 7f4635af), traced from /Users/kevinb/Code/cc15/cad/Project-CC15.kicad_sch
// + child sheets and .kicad_pcb, plus QACode_27's own board_config.h (which
// already targets this board, since QACode_27's QA self-test is CC15
// hardware). This is the content board_config.h carried unlabeled before
// the profile split (Nexus ef0a4116) — moved here verbatim, nothing
// changed.
//
// Bench note: only ONE CC15 exists (June CC15, MAC f8:5b:1b:ba:50:10) and it
// carries the LoRa v2 work (Nexus 17091fac). Never flash it for this port
// without Jared clearing it against the LoRa bench schedule, and restore
// the LoRa image after testing.
#pragma once

#define BOARD_NAME "CC15"

#define HAS_STATUS_LED     1  // single NeoPixel on GPIO21
#define HAS_NEOPIXEL_STRIP 0  // 6-pixel strip on GPIO18 — not stuffed
#define HAS_STATIC_LEDS    0  // 6 discrete LEDs on GPIO13-17,46 — not stuffed
#define HAS_ROTARY_ENCODER 0  // GPIO45/48/20 — not stuffed (empty sheet)
#define HAS_TOUCH          1  // board_config.h/pins.h say FT6336U on GPIO8/9 I2C —
                               // NOT independently confirmed by touch-IC symbol
                               // name in Screens.kicad_sch this session. One more
                               // pass needed before shipping touch-dependent UI.
#define HAS_FUEL_GAUGE     1  // MAX17048 on the same I2C bus
#define HAS_BUZZER         1  // GPIO19
#define HAS_SD             1  // SPI on GPIO35/36/37/47
#define HAS_WIFI           1
#define HAS_CORNER_LEDS    0  // 2-LED WS2812 chain (D18/D19) on GPIO1 — production
                               // PCB rev; gated on Gilfoyle's Bling soak re-test
                               // (see QACode_27/lib/BadgeHAL/include/board_config.h
                               // history) before flipping to 1 here too.

// LoRa satellite add-on (RFM95/SX1276) on the 1x08 breakout — present on
// CC15 only. Requires HAS_STATIC_LEDS 0 and HAS_NEOPIXEL_STRIP 0 (shares
// GPIO13-18 with both).
#define HAS_LORA           1

// SW1/SW2 are BOOT and RESET, not user buttons — GPIO38/39 are unconnected
// on this board.
#define HAS_BUTTONS        0
