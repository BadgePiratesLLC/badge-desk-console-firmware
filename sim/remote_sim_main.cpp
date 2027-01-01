// Headless pictures of every TV Room remote state (Nexus 3844dcbc).
// Draws with the real RoomRemoteView; see sim/Makefile for what is and is
// not the real thing.
#include <lvgl.h>
#include <cstdio>
#include <cstring>
#include <string>
#include "Console/RoomRemoteView.h"
#include "png_out.h"

using namespace RoomRemoteCore;

alignas(64) static uint8_t s_buf[320 * 240 * 2];

static void flush_cb(lv_display_t* d, const lv_area_t*, uint8_t*) { lv_display_flush_ready(d); }

static void spin() {
    for (int i = 0; i < 8; i++) { lv_tick_inc(20); lv_timer_handler(); }
}

static std::string g_out;

static void shot(const char* name, RemoteModel m) {
    lv_obj_t* scr = lv_screen_active();
    lv_obj_clean(scr);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(scr, 0, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    RoomRemoteView view;
    view.build(scr, nullptr, nullptr);
    view.render(m);
    spin();
    std::string path = g_out + "/" + name + ".png";
    if (!sim_write_png565(path.c_str(), s_buf, 320, 240)) { std::fprintf(stderr, "write failed: %s\n", path.c_str()); }
    else std::printf("wrote %s\n", path.c_str());
    view.destroy();
}

static void setStr(char* dst, size_t n, const char* s) { std::strncpy(dst, s, n - 1); dst[n - 1] = 0; }

static RemoteModel base() {
    RemoteModel m;
    m.back10 = Back10Look::Ready; // Kare's pictures; the real default today is NotTested (see sheet)
    return m;
}
static RemoteModel playing(const char* app, const char* title) {
    RemoteModel m = base();
    m.play = Play::Playing;
    setStr(m.app, sizeof(m.app), app);
    setStr(m.title, sizeof(m.title), title);
    return m;
}

int main(int argc, char** argv) {
    g_out = argc > 1 ? argv[1] : "out";
    lv_init();
    lv_display_t* d = lv_display_create(320, 240);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, s_buf, nullptr, sizeof(s_buf), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, flush_cb);

    // 1. Main states (Kare's sheet_overview)
    { RemoteModel m = playing("Netflix", "The Last of Us");
      m.lights[0] = Light::On; shot("01_netflix_playing", m); }
    { RemoteModel m = playing("Disney+", "The Lord of the Rings: The Fellowship of the Ring (Extended)");
      m.play = Play::Paused; m.lights[1] = Light::On; m.lights[2] = Light::On; shot("02_disney_paused_long_title", m); }
    { RemoteModel m = playing("YouTube", ""); m.lights[0] = Light::On; shot("03_youtube_no_title", m); }
    { RemoteModel m = base(); shot("04_nothing_playing", m); }

    // 2. Touch and result states (Kare's sheet_states)
    { RemoteModel m = playing("Netflix", "The Last of Us"); m.lights[0] = Light::On;
      m.pressed = Ctl::PlayPause; shot("05_pressed_play", m); }
    { RemoteModel m = playing("Netflix", "The Last of Us"); m.lights[0] = Light::On;
      m.pressed = Ctl::Back10; shot("05b_pressed_back10", m); }
    { RemoteModel m = playing("Netflix", "The Last of Us"); m.lights[0] = Light::On;
      m.pressed = Ctl::VolUp; shot("05c_pressed_vol_up", m); }
    { RemoteModel m = playing("Netflix", "The Last of Us"); m.lights[0] = Light::On;
      m.back10 = Back10Look::Waiting; shot("06a_back10_waiting", m); }
    { RemoteModel m = playing("Netflix", "The Last of Us"); m.lights[0] = Light::On;
      m.back10 = Back10Look::DidntWork; shot("06_back10_didnt_work", m); }
    { RemoteModel m = playing("Prime Video", "The Boys"); m.lights[0] = Light::On;
      m.back10 = Back10Look::NotInApp; shot("07_back10_not_in_app", m); }
    { RemoteModel m = playing("Netflix", "The Last of Us"); m.lights[0] = Light::On;
      m.back10 = Back10Look::NotTested; shot("08_back10_not_tested_yet", m); }
    { RemoteModel m = playing("Netflix", "The Last of Us"); m.lights[0] = Light::On;
      m.lightWaiting[1] = true; shot("09_light_waiting", m); }
    { RemoteModel m = playing("Netflix", "The Last of Us"); m.lights[0] = Light::On;
      m.play = Play::Paused; m.tvStateKnown = false; m.lights[1] = Light::Unknown;
      shot("10_state_unknown", m); }
    { RemoteModel m = playing("Netflix", "The Last of Us"); m.playWaiting = true;
      m.lights[0] = Light::On; shot("10b_play_waiting", m); }

    // 3. No connection: status follows Wi-Fi and Home Assistant, never "Waiting"
    { RemoteModel m = playing("Netflix", "The Last of Us"); m.link = Link::NoHa;
      for (auto& l : m.lights) l = Light::Unknown; shot("11_no_connection_home_assistant", m); }
    { RemoteModel m = playing("Netflix", "The Last of Us"); m.link = Link::NoWifi;
      for (auto& l : m.lights) l = Light::Unknown; shot("12_no_connection_wifi", m); }

    // 4. Night (Kare's sheet_night)
    { RemoteModel m = playing("Netflix", "The Last of Us"); m.night = true; m.lights[0] = Light::On;
      setStr(m.clock, sizeof(m.clock), "11:05 PM"); shot("13_night_playing", m); }
    { RemoteModel m = base(); m.night = true; m.lights[1] = Light::On;
      setStr(m.clock, sizeof(m.clock), "11:05 PM"); shot("14_night_idle", m); }
    { RemoteModel m = playing("Netflix", "The Last of Us"); m.night = true; m.link = Link::NoHa;
      for (auto& l : m.lights) l = Light::Unknown; shot("15_night_no_connection", m); }

    return 0;
}
