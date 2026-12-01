#pragma once

#include <Arduino.h>
#include <Adafruit_NeoPixel.h>

// Declare shared variables for LED colors and count
extern uint32_t colors[];
extern int numColors;
void printDeviceInfo();

// Run all hardware self-tests and report results.
//
// Interactive: tests that only a human can judge (display, buzzer, status LED)
// prompt for a touch or an ENTER press to confirm. Use when someone is holding
// the badge.
void runHardwareSelfTest();

// Automatic subset — runs only the tests a machine can judge on its own (I2C
// scan, fuel gauge, SD, WiFi scan). Human-confirm tests report SKIP rather than
// pass unattended. Use when driving the badge over serial with nobody watching.
void runHardwareSelfTestAuto();

// Factory floor mode (Nexus fcc5e122) — everything runHardwareSelfTestAuto()
// covers, PLUS the three checks nothing but a person can judge: display,
// status LED, buzzer (docs/bringup-checklist.md section 3). No "touch
// anywhere" or button prompts — touch is credited from whichever YES/NO
// button the operator already pressed to answer those three, so a factory
// operator never has to do anything beyond watch/listen and tap Yes/No.
void runHardwareSelfTestFactory();

// Ask for an interactive self-test on the next loop() pass. Safe to call from
// an LVGL event callback — the test itself blocks and draws outside LVGL, so it
// must not run inside one.
void qaRequestSelfTest();

// Sweep 902-928 MHz and report the per-channel noise floor plus LoRa preamble
// (CAD) detections. Receive-only — it never transmits, which is what makes it
// safe to run with no antenna fitted.
//
// onScreen draws progress and a scrollable result table on the badge; serial
// output happens either way, so a scan can always be diffed against a later run.
void loraBandScan(bool onScreen = false);

// Camp on one frequency and report energy above the measured floor.
void loraListen(uint32_t mhz, uint32_t seconds);

// Ask for a band scan on the next loop() pass. Safe from an LVGL callback.
void qaRequestLoraScan();

// Loop hook: services a pending qaRequestSelfTest() and polls Serial for a QA
// command. Recognises "qa" (interactive), "qa auto" (unattended), and
// "qa factory" (factory floor mode, Nexus fcc5e122).
void qaSerialPoll();