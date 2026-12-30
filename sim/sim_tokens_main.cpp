// Headless, native render of desk_console's CardApp Grid screen (Nexus
// 365ba2c6) — closes the "no headless sim for desk_console's CardApp yet"
// gap the 2.3.0 CHANGELOG's "Known gaps" section called out.
//
// Links the REAL src/Console/Apps/CardApp.cpp and src/Console/CardIcons.cpp
// unmodified — the exact drawing code the esp32-s3/desk_console firmware
// build compiles (see ../platformio.ini [env:esp32-s3]'s build_src_filter,
// which does not exclude either file). Only the platform seam — NVS-backed
// CardStore, Arduino-framework AuthToken/ActionClient/WiFi/OTA getters — is
// replaced with host stand-ins under sim/stubs/ and sim/sim_cardstore.cpp;
// see sim/README.md for exactly what that does and doesn't prove.
//
// No SDL, no window, no X server: renders into an LV_DISPLAY_RENDER_MODE_DIRECT
// buffer and dumps straight to PNG.
#include <lvgl.h>
#include <cstdio>
#include <cstring>

#include "Console/Apps/CardApp.h"
#include "Console/CardStore.h"
#include "Console/AuthToken.h" // sim stub — simConsumedFlag()
#include "Console/ConnectionStatus.h" // sim stub — simStateOverride()
#include "QA/Menu.h"           // sim stub — LCD_* palette
#include "sim_png.h"

namespace CardStore { void _simReset(); }

#define SCREEN_W 320
#define SCREEN_H 240

static uint8_t s_draw_buf[SCREEN_W * SCREEN_H * (LV_COLOR_DEPTH / 8)];

static void flush_cb(lv_display_t* disp, const lv_area_t*, uint8_t*) {
    lv_display_flush_ready(disp);
}

static CardApp cardApp;

static void pushCard(const char* id, const char* title, const char* value, const char* unit,
                      const char* subtitle, CardStore::CardState state, CardStore::CardIcon icon,
                      uint32_t colorHex, int16_t order, uint32_t ttlSeconds = 0) {
    CardStore::Card c;
    strncpy(c.id, id, sizeof(c.id) - 1);
    strncpy(c.title, title, sizeof(c.title) - 1);
    strncpy(c.value, value, sizeof(c.value) - 1);
    strncpy(c.unit, unit, sizeof(c.unit) - 1);
    strncpy(c.subtitle, subtitle, sizeof(c.subtitle) - 1);
    c.state = state;
    c.icon = icon;
    c.color = colorHex;
    c.order = order;
    c.ttlSeconds = ttlSeconds;
    c.receivedAtMs = millis();
    CardStore::upsert(c);
}

static void render(const char* outPath, bool settings = false, int32_t settingsTab = 0, bool connDetail = false, bool pairing = false, bool sleepSettings = false, int detailIdx = -1) {
    lv_obj_t* scr = lv_scr_act();
    lv_obj_clean(scr);
    lv_obj_set_flex_flow(scr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(scr, 0, 0);
    lv_obj_set_style_bg_color(scr, LCD_GROUND, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    // Mirrors AppManager::init()'s header(hidden)+content(flex_grow 1)
    // split for a fullScreen() app — see src/Console/AppManager.cpp.
    lv_obj_t* header = lv_obj_create(scr);
    lv_obj_set_size(header, lv_pct(100), 28);
    lv_obj_add_flag(header, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t* content = lv_obj_create(scr);
    lv_obj_set_flex_grow(content, 1);
    lv_obj_set_width(content, lv_pct(100));
    lv_obj_set_style_pad_all(content, 0, 0);
    lv_obj_set_style_radius(content, 0, 0);
    lv_obj_set_style_border_width(content, 0, 0);
    lv_obj_set_style_shadow_width(content, 0, 0);
    lv_obj_set_style_bg_color(content, LCD_GROUND, 0);
    lv_obj_set_style_bg_opa(content, LV_OPA_COVER, 0);

    cardApp.onEnter(content);
    // Nexus b72414ab: jumps straight to Settings for callers that want
    // that screen rendered instead of Grid — see CardApp.h's
    // debugEnterSettingsForSim() (sim-only, never compiled into firmware).
    // Nexus 02dd5670: Settings is now a 4-tab view, not a scrolling list —
    // settingsTab picks which tab (0=Display,1=Network,2=Device,3=Updates)
    // is active when the screenshot is taken.
    if (settings) cardApp.debugEnterSettingsForSim();
    if (settings) cardApp.debugSetSettingsTabForSim((uint32_t)settingsTab);
    // Nexus ad98fbf6: header connection-detail popup, now carrying the
    // same Check-for-update/Update-now row as Settings.
    if (connDetail) cardApp.debugEnterConnDetailForSim();
    // Nexus 474052c6: the Pairing screen ("setup" mockup state) — only
    // reachable in real touch via a tap on the unpaired center tile.
    if (pairing) cardApp.debugEnterPairingForSim();
    // Nexus 5532d64a: Sleep & Display screen, reached from Settings'
    // DISPLAY section — see CardApp.h's debugEnterSleepSettingsForSim().
    if (sleepSettings) cardApp.debugEnterSleepSettingsForSim();
    if (detailIdx >= 0) cardApp.debugShowDetailForSim(detailIdx);

    // lv_conf.h has no LV_TICK_CUSTOM hook, so lv_tick_get() never moves on
    // its own — lv_timer_handler()'s internal display-refresh timer only
    // fires once elapsed ticks clear its period, which without this never
    // happens past the very first call in the whole program. Without it,
    // this render()'s six lv_timer_handler() calls below all see "0ms
    // elapsed" and skip repainting, leaving the PREVIOUS render()'s pixels
    // in s_draw_buf — exactly how grid_two_plus_empty.png first came out
    // byte-identical to grid_six_tiles.png.
    for (int i = 0; i < 6; i++) {
        lv_tick_inc(10);
        lv_timer_handler();
    }

    lv_display_t* disp = lv_display_get_default();
    lv_display_flush_ready(disp); // no-op if already idle
    sim_write_png(outPath, s_draw_buf, SCREEN_W, SCREEN_H);
    printf("wrote %s\n", outPath);

    cardApp.onExit();
}

// ---- Nexus 7570e7e5: how a token count reaches the card text ----------
// "host" side: OLD host sends the count as a JSON number; NEW host sends it
// already formatted with commas (src/plugins/{anthropic,openai}.mjs).
// "firmware" side: what UsageServer::copyJsonValue() does with a JSON
// number. OLD firmware = "%g" on a float (verbatim copy of the 2.6.1 code,
// the control that must fail); NEW firmware = NumberFormat exact integers.
#ifdef FW_NEW
#include "Console/NumberFormat.h"
static void fwNumberToText(char* dst, size_t n, double v) { NumberFormat::formatNumberValue(v, dst, n); }
#else
static void fwNumberToText(char* dst, size_t n, double v) { snprintf(dst, n, "%g", (float)v); }
#endif

static void hostCommas(char* dst, size_t n, long long v) {
    char t[32]; snprintf(t, sizeof(t), "%lld", v < 0 ? -v : v);
    char o[40]; size_t k = 0, L = strlen(t);
    if (v < 0) o[k++] = '-';
    for (size_t i = 0; i < L; i++) { o[k++] = t[i]; size_t r = L - 1 - i; if (r && r % 3 == 0) o[k++] = ','; }
    o[k] = 0; snprintf(dst, n, "%s", o);
}

static bool g_newHost = false;
static void pushCount(const char* title, long long v, const char* unit, int order) {
    char val[32];
    if (g_newHost) hostCommas(val, sizeof(val), v);
    else fwNumberToText(val, sizeof(val), (double)v);
    pushCard(title, "Tokens", val, unit, "", CardStore::CardState::Neutral, CardStore::CardIcon::OpenAI, 0x10A37F, order);
}
static void pushNum(const char* title, double v, const char* unit, int order) {
    char val[32]; fwNumberToText(val, sizeof(val), v);
    pushCard(title, title, val, unit, "", CardStore::CardState::Neutral, CardStore::CardIcon::None, 0x1B4F72, order);
}

static void seedTokens() {
    CardStore::_simReset();
    pushCount("12.3M", 12345678, " tok", 0);      // idx 0
    pushCount("9.99B", 9999999999LL, " tok", 1);  // idx 1
    pushCount("999,999", 999999, " tok", 2);
    pushCount("1,000", 1000, " tok", 3);
    pushCount("Negative", -1234567, " tok", 4);
    pushCard("score", "Score", "24-17", "", "", CardStore::CardState::Neutral, CardStore::CardIcon::None, 0x1B4F72, 5);
    pushCard("time", "Time", "Sun 12:00", "", "", CardStore::CardState::Neutral, CardStore::CardIcon::None, 0x1B4F72, 6);
    pushNum("Sensor", 67.45, "F", 7);
}

int main(int argc, char** argv) {
    const char* outDir = argc > 1 ? argv[1] : "out";
    const char* prefix = argc > 2 ? argv[2] : "x";

    lv_init();
    lv_display_t* disp = lv_display_create(SCREEN_W, SCREEN_H);
    lv_display_set_flush_cb(disp, flush_cb);
    lv_display_set_buffers(disp, s_draw_buf, nullptr, sizeof(s_draw_buf), LV_DISPLAY_RENDER_MODE_DIRECT);

    char path[256];
    g_newHost = argc > 3 && !strcmp(argv[3], "newhost");
    CardStore::_simReset();
    seedTokens();
    snprintf(path, sizeof(path), "%s/%s_tiles.png", outDir, prefix);
    render(path);
    for (int i : {0, 1}) {
        CardStore::_simReset();
        seedTokens();
        snprintf(path, sizeof(path), "%s/%s_detail%d.png", outDir, prefix, i);
        render(path, false, 0, false, false, false, i);
    }
    return 0;
}
