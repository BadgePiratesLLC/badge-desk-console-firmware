#pragma once

#include "Includes.h"   // Contains common definitions and includes
#include <lvgl.h> // Include the header file that defines lv_obj_t

#define TFT_HOR_RES   240
#define TFT_VER_RES   320
#define TFT_ROTATION  LV_DISPLAY_ROTATION_270

// ---------------------------------------------------------------------------
// Centralised display palette — ONE place. Every screen must use these.
//
// It lives here rather than in Menu.cpp because Menu_Wifi.cpp and schedule.cpp
// draw on the same ground and previously had no shared name to reach for —
// which is exactly how they ended up with hardcoded 0x000000 labels that went
// invisible the moment the theme went dark, and survived two theme passes.
//
// LCD_INK is the ONLY correct colour for body text. Do not hardcode a text
// colour; if a new shade is genuinely needed, add it here so every screen moves
// together the next time the theme changes.
// ---------------------------------------------------------------------------
#define LCD_GROUND_HEX  0x121417   // near-black background, faint blue bias
#define LCD_CELL_HEX    0x1F242B   // lifted surface / card bg
#define LCD_INK_HEX     0xE9ECEF   // near-white foreground text
#define LCD_ACCENT_HEX  0x2F81F7   // single accent colour

#define LCD_GROUND  lv_color_hex(LCD_GROUND_HEX)
#define LCD_CELL    lv_color_hex(LCD_CELL_HEX)
#define LCD_INK     lv_color_hex(LCD_INK_HEX)
#define LCD_ACCENT  lv_color_hex(LCD_ACCENT_HEX)

// Status shades, chosen to stay legible ON LCD_GROUND. The old 0x008000 /
// 0xFF0000 pair was picked against a light background and is far too dark
// here — pure red on near-black is about 2:1 contrast.
#define LCD_OK     lv_color_hex(0x30D158)   // success green
#define LCD_WARN   lv_color_hex(0xFFD60A)   // warning amber (Nexus 4ea60fad: CardState::Warn used
                                             // to render as LCD_ACCENT blue, which reads as "info",
                                             // not "warn" — amber is the conventional third rung of
                                             // the ok/warn/err traffic-light CardApp's state dot uses)
#define LCD_ERR    lv_color_hex(0xFF453A)   // error red
#define LCD_MUTED  lv_color_hex(0xAEAEB2)   // secondary text
#define LCD_WARM   lv_color_hex(0x4A3016)   // warm amber-brown tile bg for a lit lightbulb tile
                                             // (Nexus ed8273ef item 1) — distinct hue from the
                                             // cool LCD_CELL/LCD_GROUND neutrals so "on" reads as
                                             // warm at a glance, not just "a different grey". Must
                                             // match data/layout.html's .bulb-on CSS rule exactly —
                                             // that's the "console + web editor share one map" bar.

// Compile-time guard against a half-applied theme. Written in terms of the
// _HEX macros so it actually tracks them — asserting on two literals would
// compare the constants to themselves and could never fire.
//
// Crude on purpose: it catches ink == ground (a blank screen, which is the bug
// this release fixes) and ink == cell (invisible text on cards). It cannot
// judge contrast, so it is a floor, not a substitute for looking at the panel.
static_assert(LCD_INK_HEX != LCD_GROUND_HEX,
              "Badge theme: LCD_INK == LCD_GROUND — body text would be invisible");
static_assert(LCD_INK_HEX != LCD_CELL_HEX,
              "Badge theme: LCD_INK == LCD_CELL — text on cards would be invisible");

extern Adafruit_MAX17048 max17048; // Extern declaration for use in menu.cpp

// WiFi-related global variables
extern lv_obj_t * WifiWindow;
extern lv_obj_t * WifiScanWindow;
extern lv_obj_t * keyboard;
extern lv_obj_t * password_textarea;
extern String selected_ssid;

void create_main_menu(bool show_ota_check = true);
extern lv_obj_t * main_menu;
// Declare other global variables if needed

// Function prototypes for creating windows/menus
void create_back_button(lv_obj_t * parent);
void create_battery_window();
void create_buzzer_window();
void create_neo_window();
void create_sd_card_window();
void create_wifi_scan_window();
void create_wifi_window();
void create_wifi_scan_window();
void create_system_info_window();
void create_credits_window();
void create_checkin_window();
bool isVersionNewer(const String& online, const String& local);