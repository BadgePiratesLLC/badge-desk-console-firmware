#pragma once
// Host-sim stand-in for include/QA/Menu.h (Nexus 365ba2c6).
//
// CardApp.cpp only reaches into the real Menu.h for the LCD_* palette
// (copied verbatim below, so sim colors match the firmware exactly) plus
// BADGE_CODE_NAME/getConnectedWiFiSSID()/getWiFiIPAddress()/
// OTA::otaStatusLine(), which it only touches in buildEmptyState() (the
// zero-cards fallback). The real Menu.h gets those from Includes.h, a huge
// Arduino-framework aggregate header this sim doesn't build against — see
// sim/README.md.
#include "ArduinoCompat.h"
#include <lvgl.h>

#define LCD_GROUND_HEX  0x121417
#define LCD_CELL_HEX    0x1F242B
#define LCD_INK_HEX     0xE9ECEF
#define LCD_ACCENT_HEX  0x2F81F7

#define LCD_GROUND  lv_color_hex(LCD_GROUND_HEX)
#define LCD_CELL    lv_color_hex(LCD_CELL_HEX)
#define LCD_INK     lv_color_hex(LCD_INK_HEX)
#define LCD_ACCENT  lv_color_hex(LCD_ACCENT_HEX)

#define LCD_OK     lv_color_hex(0x30D158)
#define LCD_WARN   lv_color_hex(0xFFD60A)
#define LCD_ERR    lv_color_hex(0xFF453A)
#define LCD_MUTED  lv_color_hex(0xAEAEB2)
#define LCD_WARM   lv_color_hex(0x4A3016) // Nexus ed8273ef — must match include/QA/Menu.h

#define BADGE_CODE_NAME "DESK-SIM"
#define BADGE_VERSION "2.3.0-sim"

inline String getConnectedWiFiSSID() { return "sim-wifi"; }
inline String getWiFiIPAddress() { return "0.0.0.0"; }

namespace OTA {
inline String otaStatusLine() { return "sim"; }
// Nexus ad98fbf6: CardApp.cpp's updateRowClickedHandler() only reaches
// installUpdate() when OtaWorker::availableVersion() reports a newer
// version — the sim stub for that (sim/stubs/Console/OtaWorker.h) always
// says no, so installUpdate() is never actually called here; this exists
// only so the call site links.
inline String checkForNewerVersion() { return ""; }
inline void installUpdate(const String& /*toVersion*/) {}
} // namespace OTA
