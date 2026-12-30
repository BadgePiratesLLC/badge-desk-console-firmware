// Host-side compile-time checks for the board profiles — Nexus 81b2e91a.
//
//   g++ -std=c++17 -I lib/BadgeHAL/include -o /tmp/board_profile_test test/board_profile_test.cpp
//   /tmp/board_profile_test
//
// pins.h names ESP-IDF GPIO_NUM_x constants for the touch pins; give them
// plain integer values here so pins.h compiles on a stock g++.
#include <cstdio>
#define GPIO_NUM_3 3
#define GPIO_NUM_7 7
#define GPIO_NUM_8 8
#define GPIO_NUM_9 9

#ifndef BOARD_PROFILE_CC14
#ifndef BOARD_PROFILE_CC15
#define BOARD_PROFILE_CC13  // board_config.h's default; stated so a reader sees it
#endif
#endif

#include "pins.h"  // pulls in board_config.h first, so the profile can override pins

#if defined(BOARD_PROFILE_CC13)
// Project-CC13.kicad_pcb (md5 ff7c4a36e2aac7c990325f9b9b403542):
//   J3 pins 10..13 = IO9 (SCL), IO3 (RST), IO8 (SDA), IO7 (INT)
//   SW10 knob: A=IO40, B=IO48, push=IO20
static_assert(HAS_TOUCH == 1, "CC13 has touch (FT6336U on the display module)");
static_assert(TOUCH_I2C_SCL == 9 && TOUCH_RST == 3 && TOUCH_I2C_SDA == 8 && TOUCH_INT_PIN == 7,
              "touch pins must match J3 pins 10..13");
static_assert(ENCODER_PIN_A == 40, "CC13 knob A is IO40, not pins.h's 45");
static_assert(ENCODER_PIN_B == 48, "CC13 knob B is IO48");
static_assert(ENCODER_BUTTON_PIN == 20, "CC13 knob push is IO20");
#ifndef CC13_KNOB_FITTED
static_assert(HAS_ROTARY_ENCODER == 0, "knob is not fitted: encoder must be off by default");
#else
static_assert(HAS_ROTARY_ENCODER == 1, "CC13_KNOB_FITTED turns the encoder on");
#endif
#elif defined(BOARD_PROFILE_CC14) || defined(BOARD_PROFILE_CC15)
// CC14/CC15 keep the pins.h defaults.
static_assert(ENCODER_PIN_A == 45, "CC14/CC15 must keep pins.h defaults");
static_assert(HAS_ROTARY_ENCODER == 0, "no encoder on CC14/CC15");
#endif

int main() { std::puts("board_profile_test ok: " BOARD_NAME); return 0; }
