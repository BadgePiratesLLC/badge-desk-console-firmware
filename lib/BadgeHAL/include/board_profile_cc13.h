// board_profile_cc13.h — what's actually populated on the CC13 badge.
//
// Source: runbooks/design/desk-console-cc13-cc14-cc15-delta.md (Nexus
// 7f4635af) in agent-repo, built from the CC13 BOM
// (hardware/deliverables/cc13-bom-2026-10-16/CC13-MainBoard-BOM.csv) since no
// editable CC13 KiCad project was found on this box — re-verify against the
// schematic if Kevin locates it in Drive.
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
#define HAS_ROTARY_ENCODER 1  // SW6, GPIO45/48/20
#define HAS_TOUCH          0  // no touch IC line item in the CC13 BOM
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
