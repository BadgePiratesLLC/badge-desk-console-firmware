// Headless pictures of the Settings > Display "Home screen" row and the Home
// screen picker (Nexus 3844dcbc), drawn by the real CardApp.cpp and
// HomeScreenPickerView.cpp. Platform seam only is stubbed (sim/stubs).
#include <lvgl.h>
#include <cstdio>
#include <string>
#include "Console/Apps/CardApp.h"
#include "Console/AppManager.h"   // sim stub
#include "QA/Menu.h"
#include "png_out.h"

alignas(64) static uint8_t s_buf[320 * 240 * 2];
static void flush_cb(lv_display_t* d, const lv_area_t*, uint8_t*) { lv_display_flush_ready(d); }
static void spin() { for (int i = 0; i < 8; i++) { lv_tick_inc(20); lv_timer_handler(); } }
static CardApp cardApp;
static std::string g_out;

static void shot(const char* name, RoomRemoteCore::HomeScreen home, bool picker) {
    AppManager::setHomeScreen(home);
    lv_obj_t* scr = lv_screen_active();
    lv_obj_clean(scr);
    lv_obj_set_flex_flow(scr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(scr, 0, 0);
    lv_obj_set_style_bg_color(scr, LCD_GROUND, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_t* content = lv_obj_create(scr);
    lv_obj_set_flex_grow(content, 1);
    lv_obj_set_width(content, lv_pct(100));
    lv_obj_set_style_pad_all(content, 0, 0);
    lv_obj_set_style_radius(content, 0, 0);
    lv_obj_set_style_border_width(content, 0, 0);
    lv_obj_set_style_bg_color(content, LCD_GROUND, 0);
    lv_obj_set_style_bg_opa(content, LV_OPA_COVER, 0);
    cardApp.onEnter(content);
    cardApp.debugEnterSettingsForSim();
    cardApp.debugSetSettingsTabForSim(0);
    if (picker) cardApp.debugEnterHomePickerForSim();
    spin();
    std::string path = g_out + "/" + name + ".png";
    if (sim_write_png565(path.c_str(), s_buf, 320, 240)) std::printf("wrote %s\n", path.c_str());
    cardApp.onExit();
}

int main(int argc, char** argv) {
    g_out = argc > 1 ? argv[1] : "out";
    lv_init();
    lv_display_t* d = lv_display_create(320, 240);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, s_buf, nullptr, sizeof(s_buf), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, flush_cb);

    shot("20_settings_display_tvroom", RoomRemoteCore::HomeScreen::TvRoom, false);
    shot("21_home_screen_picker_tvroom_in_use", RoomRemoteCore::HomeScreen::TvRoom, true);
    shot("22_settings_display_classic", RoomRemoteCore::HomeScreen::Classic, false);
    shot("23_home_screen_picker_classic_in_use", RoomRemoteCore::HomeScreen::Classic, true);
    return 0;
}
