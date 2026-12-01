#pragma once

// Deliberately does NOT include the application's Includes.h umbrella header.
// A hardware module that pulls in the app's headers is not a layer, it is a
// knot: it means the HAL cannot be built, tested, or reused without dragging
// the QA menus, OTA client and schedule parser along with it. Include only what
// this header's own declarations need.
#include <Arduino.h>
#include <TFT_eSPI.h>

// The one shared display instance, defined in Screen_Module.cpp.
extern TFT_eSPI tft;

// Panel native resolution, in PORTRAIT. The display is driven rotated 270 into
// landscape (320x240), but the FT6336U reports touches in this portrait space —
// which is why Screen_Module_GetTouch() coordinates do not line up with anything
// you draw after setRotation(3), and why interactive UI should go through LVGL.
//
// These were previously reached only transitively, via the application's
// Includes.h -> QA/Menu.h. A hardware module depending on the app's menu header
// for its own panel dimensions is the coupling this library exists to remove.
// Guarded because main.cpp and Menu.h still define them identically.
#ifndef TFT_HOR_RES
#define TFT_HOR_RES 240
#endif
#ifndef TFT_VER_RES
#define TFT_VER_RES 320
#endif

// Function declarations
void setScreenRotation(uint8_t rotation);
void displayInitializingMessage();
void displayInitializingWifiMessage();
void displayCheckingForUpdatesMessage();
void displayWelcomeMessage();
void displayCoordinates(uint x, uint y);
void Screen_Module_InitTouch();
bool Screen_Module_GetTouch(uint16_t &x, uint16_t &y);
void displayBootStatusLine(const char* msg, bool success = true);
void displayBootTerminalHeader();