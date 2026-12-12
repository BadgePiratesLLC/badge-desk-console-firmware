// board_profile_cc14.h — what's actually populated on the CC14 badge.
//
// Source: runbooks/design/desk-console-cc13-cc14-cc15-delta.md (Nexus
// 7f4635af) in agent-repo, traced from
// /Users/kevinb/Code/CactusCon14/CAD/CC14.kicad_sch + child sheets and
// CC14.kicad_pcb (runbooks/design/cc14-desk-console-hardware-truth.md,
// Nexus 8fff3f4b). Not yet bench-verified against real CC14 hardware for
// the desk console build (Nexus ef0a4116) — only QA/schematic-traced.
#pragma once

#define BOARD_NAME "CC14"

#define HAS_STATUS_LED     1  // single NeoPixel, GPIO21
#define HAS_NEOPIXEL_STRIP 1  // 9x WS2812B addressable, GPIO18 (LEDs.kicad_sch)
#define HAS_STATIC_LEDS    1  // 6 discrete LEDs, GPIO13-17,46
#define HAS_ROTARY_ENCODER 0  // RotaryEncoders.kicad_sch empty — not stuffed
#define HAS_TOUCH          0  // confirmed absent: no touch IC anywhere on this board
#define HAS_FUEL_GAUGE     1
#define HAS_BUZZER         1  // BZ1, CC14.kicad_sch:7589
#define HAS_SD             1  // MicroSDCard.kicad_sch present
#define HAS_WIFI           1
#define HAS_CORNER_LEDS    0  // CC15-only chain; no such hardware on CC14

// No LoRa add-on header on CC14. Static LEDs (13-17) and the NeoPixel strip
// (18) are stuffed here, so those pins are genuinely in use.
#define HAS_LORA           0

// SW4=Enter, SW5=Back (CC14.kicad_sch:7785/7230) — live buttons, same as CC13.
// No rotary encoder, unlike CC13.
#define HAS_BUTTONS        1
