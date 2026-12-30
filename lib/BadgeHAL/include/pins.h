// pins.h
#pragma once

// A board profile may override a pin below by defining it first (CC13 does for
// the rotary knob: its SW10 is on IO40/IO48/IO20, not the 45/48/20 here).
#include "board_config.h"

// Define LED pins
#define LED_PIN_1 13
#define LED_PIN_2 14
#define LED_PIN_3 15
#define LED_PIN_4 16
#define LED_PIN_5 17
#define LED_PIN_6 46

// Define NeoPixel pin and number of LEDs
#define STATUS_LED_PIN 21
#define NUM_STATUS_LEDS 1  // Update this if you add more NeoPixels

// Define NeoPixel RGB LED pin and number of LEDs on GPIO18
#define NEOPIXEL_PIN 18
#define NUM_NEOPIXELS 6

// Define Buzzer pin
#define BUZZER_PIN 19

// Define Rotary Encoder pins
#ifndef ENCODER_PIN_A
#define ENCODER_PIN_A 45
#endif
#ifndef ENCODER_PIN_B
#define ENCODER_PIN_B 48
#endif
//
// ⚠ ENCODER_BUTTON_PIN (20) is DOUBLE-BOOKED with LoRa v2's onboard SX1262
// BUSY line (see runbooks/design/lora-v2-design-proposal.md, Option C pin
// map). Safe today only because HAS_ROTARY_ENCODER 0 — not stuffed on this
// prototype. If a future board stuffs the rotary encoder, GPIO20 collides
// with LoRa BUSY and one of the two has to move. Do not enable both.
#ifndef ENCODER_BUTTON_PIN
#define ENCODER_BUTTON_PIN 20
#endif

// Define Boot Button pin
#define BOOT_BUTTON_PIN 0

// Define SD Card SPI pins
#define SD_MOSI 35
#define SD_SCK 36
#define SD_MISO 37
#define SD_CS 47

// Define pins for Button_Enter and Button_Back
#define BUTTON_ENTER_PIN 38
#define BUTTON_BACK_PIN 39

// Define pins for TFT display
#define TFT_RESET 4   // Define as per your setup
#define TFT_DC    5   // Data/Command pin
#define TFT_LED   6   // Backlight control pin
#define TFT_CS    10  // Chip select for TFT
#define TFT_MOSI  11  // MOSI for TFT
#define TFT_SCK   12  // SCK for TFT

// LoRa satellite add-on (RFM95 / SX1276) on the 1x08 breakout header.
//
// ⚠ These GPIOs are DOUBLE-BOOKED in this header. LED_PIN_1..5 (13-17) and
// NEOPIXEL_PIN (18) name the same pins. That is safe ONLY because the CC15
// prototype has HAS_STATIC_LEDS 0 and HAS_NEOPIXEL_STRIP 0 — neither is
// stuffed, so the pins are genuinely free and routed only to the breakout.
// If a future board stuffs the 6-pixel strip, NEOPIXEL_PIN 18 collides with
// LORA_DIO0 and one of the two has to move. Do not enable both.
//
// Header pinout (pin 1 nearest the silk dot):
//   1=GND  2=3V3  3=IO15 MOSI  4=IO16 MISO  5=IO17 RESET
//   6=IO18 DIO0   7=IO14 SCK   8=IO13 NSS
#define LORA_NSS   13
#define LORA_SCK   14
#define LORA_MOSI  15
#define LORA_MISO  16
#define LORA_RST   17
#define LORA_DIO0  18

// Corner status LEDs (production PCB rev) — 2-LED WS2812 chain, daisy-chained
// DIN->DOUT->DIN: D18=SOUTH, D19=WEST. East LED (D20) was dropped from the
// board (Kevin's decision, Nexus 00868ace / 2026-11-08); D19 is now the end
// of the chain. Single chain on GPIO1/IO01, a separate net and pin from
// NEOPIXEL_PIN 18/GPIO18 (the unrelated 6-pixel strip for the 1x08 LoRa
// breakout header, not stuffed on this rev). GPIO1 is otherwise unused in
// this header, so there is no conflict.
// See HAS_CORNER_LEDS in board_config.h — assembled boards may not have this
// chain stuffed yet.
#define CORNER_LED_PIN 1
#define NUM_CORNER_LEDS 2

// Define pins for touch interface, if used
#define TOUCH_INT_PIN   GPIO_NUM_7
#define TOUCH_I2C_SDA	GPIO_NUM_8
#define TOUCH_I2C_SCL 	GPIO_NUM_9
#define TOUCH_RST	    GPIO_NUM_3