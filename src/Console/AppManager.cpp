#include "Console/AppManager.h"
#include "Console/Apps/CardApp.h"
#include "Console/Apps/AgentStatusApp.h"
#include "Console/Apps/PetApp.h"
#include "Console/Apps/RoomRemoteApp.h"
#include <Preferences.h>
#include "Hardware/RotaryEncoder_Module.h"
#include "board_config.h"
#include "QA/Menu.h" // LCD_* palette - same source CardApp.cpp already uses

namespace AppManager {

namespace {

// The one line a new app adds. Order here is switch order.
//
// TokenMeterApp was replaced by CardApp (Nexus 7c9c1a15): the badge no
// longer runs one hand-written renderer per feed, it runs one generic
// card renderer fed by CardStore. AgentStatusApp/PetApp are untouched —
// out of scope for the card-schema migration.
CardApp cardApp;
AgentStatusApp agentStatusApp;
PetApp petApp;
// The TV Room remote is deliberately NOT in APP_LIST: the encoder must never
// cycle into it. It is entered only through showHome()/the home-screen choice
// (Nexus 3844dcbc).
RoomRemoteApp roomRemoteApp;
IApp* APP_LIST[] = { &cardApp, &agentStatusApp, &petApp };
constexpr size_t APP_COUNT = sizeof(APP_LIST) / sizeof(APP_LIST[0]);

int activeIndex = 0;
IApp* remoteActive = nullptr; // non-null while the TV Room remote is on screen
IApp* active() { return remoteActive ? remoteActive : APP_LIST[activeIndex]; }
lv_obj_t* header = nullptr;
lv_obj_t* headerLabel = nullptr;
lv_obj_t* content = nullptr;

void switchTo(int index) {
    if (index < 0) index = APP_COUNT - 1;
    if (index >= (int)APP_COUNT) index = 0;

    if (content) {
        active()->onExit();
        lv_obj_clean(content);
    }
    remoteActive = nullptr;
    activeIndex = index;
    // Nexus 4ea60fad: a fullScreen() app gets the whole panel, no reserved
    // app-name bar. LV_OBJ_FLAG_HIDDEN drops `header` out of root's column
    // flex entirely, so `content` (flex_grow 1) expands to fill the space
    // on its own — no separate resize of `content` needed here.
    if (APP_LIST[activeIndex]->fullScreen()) {
        lv_obj_add_flag(header, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(header, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(headerLabel, APP_LIST[activeIndex]->name());
    }
    APP_LIST[activeIndex]->onEnter(content);
}

void enterRemote() {
    if (content) {
        active()->onExit();
        lv_obj_clean(content);
    }
    remoteActive = &roomRemoteApp;
    lv_obj_add_flag(header, LV_OBJ_FLAG_HIDDEN); // full screen
    roomRemoteApp.onEnter(content);
}

constexpr const char* kHomeNs = "console";
constexpr const char* kHomeKey = "home";

} // namespace

void init(lv_obj_t* root) {
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(root, 0, 0);

    // Explicit badge styling on both chrome pieces - left at the LVGL
    // default theme's own colors/shadow/radius, `header` rendered as a plain
    // grey "card" (no bg_color override) with a soft drop shadow bleeding
    // off its bottom edge into `content`, and `content` itself got that same
    // default shadow around ITS edges too since nothing here zeroed it
    // either - together these are the vignette/blotch look on the Cards
    // screen's empty state (Nexus 08cd37a2; schedule.cpp already needed the
    // same shadow_width-0 fix once, see its create_basic_window() caller).
    header = lv_obj_create(root);
    lv_obj_set_size(header, lv_pct(100), 28);
    lv_obj_set_style_radius(header, 0, 0);
    lv_obj_set_style_border_width(header, 0, 0);
    lv_obj_set_style_shadow_width(header, 0, 0);
    lv_obj_set_style_bg_color(header, LCD_ACCENT, 0);
    lv_obj_set_style_bg_opa(header, LV_OPA_COVER, 0);

    headerLabel = lv_label_create(header);
    lv_obj_set_style_text_color(headerLabel, LCD_INK, 0);
    lv_obj_center(headerLabel);

    content = lv_obj_create(root);
    lv_obj_set_flex_grow(content, 1);
    lv_obj_set_width(content, lv_pct(100));
    // A fullScreen() app (CardApp) builds its own edge-to-edge grid straight
    // into this object — any default-theme padding left here would shrink
    // that grid away from the panel edges the same way the header bar's
    // own unzeroed padding once did (Nexus 4ea60fad).
    lv_obj_set_style_pad_all(content, 0, 0);
    lv_obj_set_style_radius(content, 0, 0);
    lv_obj_set_style_border_width(content, 0, 0);
    lv_obj_set_style_shadow_width(content, 0, 0);
    lv_obj_set_style_bg_color(content, LCD_GROUND, 0);
    lv_obj_set_style_bg_opa(content, LV_OPA_COVER, 0);

    // Nexus 3844dcbc: start on the chosen home screen. Classic is the default.
    switchTo(0);
    if (homeScreen() == RoomRemoteCore::HomeScreen::TvRoom) enterRemote();

#if HAS_ROTARY_ENCODER
    RotaryEncoder_Module_SetEncoderCallback([](long) {
        if (RotaryEncoder_Module_TurnedRight()) {
            if (!active()->onEncoderTurn(1)) { if (!remoteActive) switchTo(activeIndex + 1); };
        } else if (RotaryEncoder_Module_TurnedLeft()) {
            if (!active()->onEncoderTurn(-1)) { if (!remoteActive) switchTo(activeIndex - 1); };
        }
    });
#endif
    // No encoder on this board (HAS_ROTARY_ENCODER=0): app #1 is the only
    // app until hardware with an encoder is on the desk. This is why the
    // encoder read happens in tick() too, not only in the callback above —
    // see tick().
}

void tick() {
#if HAS_ROTARY_ENCODER
    if (RotaryEncoder_Module_TurnedRight()) {
        if (!active()->onEncoderTurn(1)) { if (!remoteActive) switchTo(activeIndex + 1); };
    } else if (RotaryEncoder_Module_TurnedLeft()) {
        if (!active()->onEncoderTurn(-1)) { if (!remoteActive) switchTo(activeIndex - 1); };
    }
#endif
    active()->onTick();
}

void routeTouch(lv_point_t point) {
    active()->onTouch(point);
}

RoomRemoteCore::HomeScreen homeScreen() {
    Preferences p;
    p.begin(kHomeNs, true);
    uint8_t stored = p.getUChar(kHomeKey, 0xFF); // 0xFF = never set
    p.end();
    return RoomRemoteCore::homeScreenFromStored(stored, RoomRemoteCore::HomeScreen::Classic);
}

void setHomeScreen(RoomRemoteCore::HomeScreen h) {
    Preferences p;
    p.begin(kHomeNs, false);
    p.putUChar(kHomeKey, (uint8_t)h);
    p.end();
}

void showHome() {
    if (homeScreen() == RoomRemoteCore::HomeScreen::TvRoom) {
        if (!remoteActive) enterRemote();
    } else {
        if (remoteActive || activeIndex != 0) switchTo(0);
        else cardApp.showGridFromHome();
    }
}

void openSettingsFromRemote() {
    switchTo(0); // leaves the remote, enters the Classic app (grid), then:
    cardApp.openSettingsFromHome();
}

} // namespace AppManager
