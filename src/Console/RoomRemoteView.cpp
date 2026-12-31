#include "Console/RoomRemoteView.h"
#include "Console/TwemojiIcons.h"
#include "Console/CardIcons.h"
#include <string.h>
#include <stdio.h>
#include <initializer_list>

using namespace RoomRemoteCore;

// Layout and colours: Kare's round 2 notes (agent-repo design/kare/50a5cf96/notes.md).
// Font: Montserrat from the firmware (the pictures use a stand-in bold sans, so text
// here is a little wider and lighter).

namespace {

struct Pal {
    uint32_t bg, tile, text, sub, play, lit, bulbOn, green, amber, offFill, gear, pressed, grey;
};
constexpr Pal DAY   = { 0x000000, 0x1F232B, 0xFFFFFF, 0x9AA6B8, 0x2F8FE8, 0x6A4217, 0xFFD23A, 0x30D158, 0xFFB020, 0x0B0D11, 0x2F81F7, 0x4A5A78, 0x6B7585 };
constexpr Pal NIGHT = { 0x000000, 0x15110E, 0xCFA57C, 0x8A6C52, 0x6B3412, 0x3D230C, 0xD9902F, 0x8A9A3A, 0xB87818, 0x0A0705, 0x5A3A1A, 0x3A2A1C, 0x5A4A3A };

lv_color_t C(uint32_t hex) { return lv_color_hex(hex); }

// Icon colour: the Back 10 ring is an arc (+ arrowhead + "10"); the others are glyph labels.
void tintIcon(lv_obj_t* icon, lv_obj_t* icon2, lv_obj_t* icon3, uint32_t hex) {
    if (!icon) return;
    if (lv_obj_check_type(icon, &lv_arc_class)) lv_obj_set_style_arc_color(icon, C(hex), LV_PART_INDICATOR);
    else lv_obj_set_style_text_color(icon, C(hex), 0);
    if (icon2) lv_obj_set_style_text_color(icon2, C(hex), 0);
    if (icon3) lv_obj_set_style_text_color(icon3, C(hex), 0);
}

void plain(lv_obj_t* o) {
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_shadow_width(o, 0, 0);
    lv_obj_set_style_radius(o, 0, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
}

lv_obj_t* text(lv_obj_t* parent, const lv_font_t* font, int x, int y) {
    lv_obj_t* l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_pos(l, x, y);
    lv_label_set_text(l, "");
    return l;
}

void setText(lv_obj_t* l, const char* t) { lv_label_set_text(l, t ? t : ""); }

// Frame colour/width drawn inside the tile (solid). A dashed frame is drawn by dashDraw().
void solidFrame(lv_obj_t* tile, uint32_t color, int w) {
    lv_obj_set_style_border_color(tile, C(color), 0);
    lv_obj_set_style_border_width(tile, w, 0);
    lv_obj_set_style_border_opa(tile, w ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
}

} // namespace

// ---- dashed frame ----------------------------------------------------------
void RoomRemoteView::dashDraw(lv_event_t* e) {
    Dash* d = (Dash*)lv_event_get_user_data(e);
    if (!d || !d->on) return;
    lv_obj_t* o = (lv_obj_t*)lv_event_get_target(e);
    lv_layer_t* layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    const int inset = 1, corner = 7;
    lv_draw_line_dsc_t ln;
    lv_draw_line_dsc_init(&ln);
    ln.color = C(d->color);
    ln.width = 2;
    ln.opa = LV_OPA_COVER;
    ln.dash_width = 6;
    ln.dash_gap = 4;
    auto seg = [&](int x1, int y1, int x2, int y2) {
        ln.p1.x = x1; ln.p1.y = y1; ln.p2.x = x2; ln.p2.y = y2;
        lv_draw_line(layer, &ln);
    };
    int x1 = a.x1 + inset, y1 = a.y1 + inset, x2 = a.x2 - inset, y2 = a.y2 - inset;
    seg(x1 + corner, y1, x2 - corner, y1);
    seg(x1 + corner, y2, x2 - corner, y2);
    seg(x1, y1 + corner, x1, y2 - corner);
    seg(x2, y1 + corner, x2, y2 - corner);
}

void RoomRemoteView::tileEvent(lv_event_t* e) {
    Slot* s = (Slot*)lv_event_get_user_data(e);
    if (!s || !s->owner || !s->owner->onTouch_) return;
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) s->owner->onTouch_(s->ctl, true, s->owner->user_);
    else if (code == LV_EVENT_CLICKED) s->owner->onTouch_(s->ctl, false, s->owner->user_);
}

lv_obj_t* RoomRemoteView::makeTile(Ctl c, int x, int y, int w, int h) {
    Slot& s = slot(c);
    s.ctl = c;
    s.owner = this;
    lv_obj_t* t = lv_obj_create(root_);
    plain(t);
    lv_obj_set_pos(t, x, y);
    lv_obj_set_size(t, w, h);
    lv_obj_set_style_radius(t, 10, 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    // Touch-down feedback (Kare): grey-blue fill with a 3 px white frame.
    lv_obj_set_style_bg_color(t, C(DAY.pressed), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(t, C(0xFFFFFF), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(t, 3, LV_STATE_PRESSED);
    lv_obj_set_style_border_opa(t, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_event_cb(t, tileEvent, LV_EVENT_PRESSED, &s);
    lv_obj_add_event_cb(t, tileEvent, LV_EVENT_CLICKED, &s);
    lv_obj_add_event_cb(t, dashDraw, LV_EVENT_DRAW_POST, &s.dash);
    s.tile = t;
    return t;
}

void RoomRemoteView::styleTile(Slot& s, uint32_t bg, uint32_t frame, int frameW, bool dashed, uint32_t dashColor) {
    lv_obj_set_style_bg_color(s.tile, C(bg), 0);
    solidFrame(s.tile, frame, frameW);
    s.dash.on = dashed;
    s.dash.color = dashColor;
    lv_obj_invalidate(s.tile);
}

void RoomRemoteView::build(lv_obj_t* parent, TouchFn onTouch, void* user) {
    onTouch_ = onTouch;
    user_ = user;
    root_ = lv_obj_create(parent);
    plain(root_);
    lv_obj_set_size(root_, 320, 240);
    lv_obj_set_pos(root_, 0, 0);
    lv_obj_set_style_bg_color(root_, C(DAY.bg), 0);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);

    // Status bar (y 0..24)
    clock_ = text(root_, &lv_font_montserrat_14, 10, 4);
    statusDot_ = lv_obj_create(root_);
    plain(statusDot_);
    lv_obj_set_size(statusDot_, 8, 8);
    lv_obj_set_style_radius(statusDot_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(statusDot_, LV_OPA_COVER, 0);
    status_ = text(root_, &lv_font_montserrat_14, 0, 4);

    // Gear: 28x22 visual at 288,2; touch area 48x32 (notes: smallest target exempt).
    {
        lv_obj_t* g = makeTile(Ctl::Gear, 288, 2, 28, 22);
        Slot& s = slot(Ctl::Gear);
        lv_obj_set_style_radius(g, 6, 0);
        lv_obj_set_ext_click_area(g, 10);
        s.label = text(g, &lv_font_montserrat_14, 0, 0);
        setText(s.label, LV_SYMBOL_SETTINGS);
        lv_obj_center(s.label);
    }

    // Now playing strip 4,28 312x44 (also the clock tile in the nothing-playing view).
    nowTile_ = lv_obj_create(root_);
    plain(nowTile_);
    lv_obj_set_pos(nowTile_, 4, 28);
    lv_obj_set_size(nowTile_, 312, 44);
    lv_obj_set_style_radius(nowTile_, 10, 0);
    lv_obj_set_style_bg_opa(nowTile_, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(nowTile_, dashDraw, LV_EVENT_DRAW_POST, &nowDash_);
    nowApp_ = text(nowTile_, &lv_font_montserrat_12, 10, 4);
    nowTitle_ = text(nowTile_, &lv_font_montserrat_18, 10, 18);
    lv_obj_set_size(nowTitle_, 200, 22); // fixed one-line height: LONG_DOT then ends the line in "..."
    lv_label_set_long_mode(nowTitle_, LV_LABEL_LONG_DOT);
    nowIcon_ = text(nowTile_, &lv_font_montserrat_14, 0, 4);
    lv_obj_set_width(nowIcon_, 70);
    lv_obj_set_pos(nowIcon_, 232, 4);
    lv_obj_set_style_text_align(nowIcon_, LV_TEXT_ALIGN_CENTER, 0);
    nowState_ = text(nowTile_, &lv_font_montserrat_12, 0, 24);
    lv_obj_set_width(nowState_, 70);
    lv_obj_set_pos(nowState_, 232, 24);
    lv_obj_set_style_text_align(nowState_, LV_TEXT_ALIGN_CENTER, 0);
    offSub_ = text(nowTile_, &lv_font_montserrat_12, 10, 26);

    // Nothing-playing view: big clock + date + "Nothing playing" inside the strip tile,
    // weather tile at 214,28 102x104.
    bigClock_ = text(nowTile_, &lv_font_montserrat_48, 0, 4);
    lv_obj_set_width(bigClock_, 206);
    lv_obj_set_style_text_align(bigClock_, LV_TEXT_ALIGN_CENTER, 0);
    bigDate_ = text(nowTile_, &lv_font_montserrat_14, 0, 62);
    lv_obj_set_width(bigDate_, 206);
    lv_obj_set_style_text_align(bigDate_, LV_TEXT_ALIGN_CENTER, 0);
    bigNothing_ = text(nowTile_, &lv_font_montserrat_12, 0, 82);
    lv_obj_set_width(bigNothing_, 206);
    lv_obj_set_style_text_align(bigNothing_, LV_TEXT_ALIGN_CENTER, 0);

    wxTile_ = lv_obj_create(root_);
    plain(wxTile_);
    lv_obj_set_pos(wxTile_, 214, 28);
    lv_obj_set_size(wxTile_, 102, 104);
    lv_obj_set_style_radius(wxTile_, 10, 0);
    lv_obj_set_style_bg_opa(wxTile_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(wxTile_, C(0x0B4752), 0); // today's teal weather tile
    wxIcon_ = CardIcons::create(wxTile_, CardStore::CardIcon::WeatherSunny, C(0xFFFFFF), C(0x0B4752), 30);
    if (wxIcon_) lv_obj_set_pos(wxIcon_, 36, 8);
    wxTemp_ = text(wxTile_, &lv_font_montserrat_28, 0, 42);
    lv_obj_set_width(wxTemp_, 102);
    lv_obj_set_style_text_align(wxTemp_, LV_TEXT_ALIGN_CENTER, 0);
    wxName_ = text(wxTile_, &lv_font_montserrat_12, 0, 82);
    lv_obj_set_width(wxName_, 102);
    lv_obj_set_style_text_align(wxName_, LV_TEXT_ALIGN_CENTER, 0);

    // Back 10, Play/Pause, Skip: y76, x 4/109/215, w 101/102/101, h 56.
    const struct { Ctl c; int x, w; } tr[3] = { { Ctl::Back10, 4, 101 }, { Ctl::PlayPause, 109, 102 }, { Ctl::Skip, 215, 101 } };
    for (auto& t : tr) {
        lv_obj_t* tile = makeTile(t.c, t.x, 76, t.w, 56);
        Slot& s = slot(t.c);
        if (t.c == Ctl::Back10) {
            // A ring open at the top-left with an arrowhead, and "10" inside:
            // the usual "back 10 seconds" mark. Colour is set via tintBack10().
            lv_obj_t* arc = lv_arc_create(tile);
            lv_obj_set_size(arc, 30, 30);
            lv_obj_set_pos(arc, (t.w - 30) / 2, 3);
            lv_arc_set_rotation(arc, 270);
            lv_arc_set_bg_angles(arc, 40, 320);
            lv_arc_set_value(arc, 100);
            lv_obj_remove_style(arc, nullptr, LV_PART_KNOB);
            lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_arc_width(arc, 3, LV_PART_MAIN);
            lv_obj_set_style_arc_width(arc, 3, LV_PART_INDICATOR);
            lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_MAIN);
            lv_obj_set_style_pad_all(arc, 0, 0);
            s.icon = arc;
            s.icon3 = text(tile, &lv_font_montserrat_10, (t.w - 30) / 2 + 18, 1);
            setText(s.icon3, LV_SYMBOL_PLAY);
            lv_obj_set_style_transform_pivot_x(s.icon3, 4, 0);
            lv_obj_set_style_transform_pivot_y(s.icon3, 4, 0);
            lv_obj_set_style_transform_rotation(s.icon3, 1800, 0); // point left
        } else {
            s.icon = text(tile, &lv_font_montserrat_28, 0, 4);
            lv_obj_set_width(s.icon, t.w);
            lv_obj_set_style_text_align(s.icon, LV_TEXT_ALIGN_CENTER, 0);
        }
        s.label = text(tile, &lv_font_montserrat_12, 0, 38);
        lv_obj_set_width(s.label, t.w);
        lv_obj_set_style_text_align(s.label, LV_TEXT_ALIGN_CENTER, 0);
        if (t.c == Ctl::Back10) {
            // The "10" sits inside the circular arrow.
            s.icon2 = text(tile, &lv_font_montserrat_12, 0, 11);
            lv_obj_set_width(s.icon2, t.w);
            lv_obj_set_style_text_align(s.icon2, LV_TEXT_ALIGN_CENTER, 0);
            setText(s.icon2, "10");
        }
    }

    // Lights: y136, x 4/110/216, 100x48.
    const int lx[3] = { 4, 110, 216 };
    for (int i = 0; i < LIGHT_COUNT; i++) {
        Ctl c = (Ctl)((int)Ctl::Light0 + i);
        lv_obj_t* tile = makeTile(c, lx[i], 136, 100, 48);
        Slot& s = slot(c);
        s.label = text(tile, &lv_font_montserrat_12, 36, 8);
        s.sub = text(tile, &lv_font_montserrat_12, 36, 26);
        s.icon = text(tile, &lv_font_montserrat_22, 8, 10); // "?" when unknown
    }

    // Volume: y188, x 4/110, 100x48.
    const struct { Ctl c; int x; const char* word; const char* sym; } vol[2] = {
        { Ctl::VolDown, 4, "Vol -", LV_SYMBOL_VOLUME_MID }, { Ctl::VolUp, 110, "Vol +", LV_SYMBOL_VOLUME_MAX } };
    for (auto& v : vol) {
        lv_obj_t* tile = makeTile(v.c, v.x, 188, 100, 48);
        Slot& s = slot(v.c);
        s.icon = text(tile, &lv_font_montserrat_22, 10, 12);
        setText(s.icon, v.sym);
        s.label = text(tile, &lv_font_montserrat_14, 44, 15);
        setText(s.label, v.word);
    }

    // Page dots (centre x241, y208) and arrow tile 272,188 44x48.
    for (int i = 0; i < 2; i++) {
        dots_[i] = lv_obj_create(root_);
        plain(dots_[i]);
        lv_obj_set_size(dots_[i], 8, 8);
        lv_obj_set_style_radius(dots_[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(dots_[i], LV_OPA_COVER, 0);
        lv_obj_set_pos(dots_[i], 233 + i * 16, 204);
    }
    {
        lv_obj_t* a = makeTile(Ctl::Arrow, 272, 188, 44, 48);
        Slot& s = slot(Ctl::Arrow);
        s.label = text(a, &lv_font_montserrat_22, 0, 12);
        setText(s.label, LV_SYMBOL_RIGHT);
        lv_obj_set_width(s.label, 44);
        lv_obj_set_style_text_align(s.label, LV_TEXT_ALIGN_CENTER, 0);
    }
}

void RoomRemoteView::renderLight(int i, const RemoteModel& m, bool night) {
    const Pal& P = night ? NIGHT : DAY;
    Ctl c = (Ctl)((int)Ctl::Light0 + i);
    Slot& s = slot(c);
    bool offline = m.link != Link::Ok;
    Light st = m.lights[i];
    bool waiting = m.lightWaiting[i] && !offline;
    bool unknown = offline || st == Light::Unknown;

    setText(s.label, lightName(i));
    lv_obj_set_style_text_color(s.label, C(unknown && !offline ? P.text : (offline ? P.sub : P.text)), 0);

    // Bulb picture: only redrawn when the on/off state changes.
    int8_t want = (unknown || waiting) ? (int8_t)0 : (st == Light::On ? 1 : 0);
    if (unknown) want = -1;
    if (s.bulbState != want) {
        if (s.bulb) { lv_obj_del(s.bulb); s.bulb = nullptr; }
        if (want >= 0) s.bulb = TwemojiIcons::create(s.tile, CardStore::CardIcon::Lightbulb, want == 1, 22);
        if (s.bulb) { lv_obj_set_pos(s.bulb, 8, 13); lv_obj_clear_flag(s.bulb, LV_OBJ_FLAG_CLICKABLE); }
        s.bulbState = want;
    }
    if (s.bulb) lv_obj_set_style_opa(s.bulb, night ? LV_OPA_60 : LV_OPA_COVER, 0);

    if (unknown) {
        setText(s.icon, "?");
        lv_obj_set_style_text_color(s.icon, C(offline ? P.amber : P.amber), 0);
        lv_obj_clear_flag(s.icon, LV_OBJ_FLAG_HIDDEN);
        setText(s.sub, "Unknown");
        lv_obj_set_style_text_color(s.sub, C(offline ? P.sub : P.amber), 0);
        styleTile(s, P.offFill, 0, 0, true, offline ? P.grey : P.amber);
    } else if (waiting) {
        lv_obj_add_flag(s.icon, LV_OBJ_FLAG_HIDDEN);
        setText(s.sub, "Waiting...");
        lv_obj_set_style_text_color(s.sub, C(P.amber), 0);
        styleTile(s, st == Light::On ? P.lit : P.tile, P.amber, 2, false, 0);
    } else {
        lv_obj_add_flag(s.icon, LV_OBJ_FLAG_HIDDEN);
        bool on = st == Light::On;
        setText(s.sub, on ? "On" : "Off");
        lv_obj_set_style_text_color(s.sub, C(on ? P.bulbOn : P.sub), 0);
        styleTile(s, on ? P.lit : P.tile, 0, 0, false, 0);
    }
}

void RoomRemoteView::render(const RemoteModel& m) {
    const Pal& P = m.night ? NIGHT : DAY;
    bool offline = m.link != Link::Ok;
    NowPlayingText np = nowPlaying(m);

    lv_obj_set_style_bg_color(root_, C(P.bg), 0);
    lv_obj_set_style_bg_color(slot(Ctl::Gear).tile, C(P.gear), 0);
    lv_obj_set_style_text_color(slot(Ctl::Gear).label, C(m.night ? P.text : 0xFFFFFF), 0);
    lv_obj_set_style_text_color(slot(Ctl::Arrow).label, C(P.sub), 0);
    lv_obj_set_style_bg_color(slot(Ctl::Arrow).tile, C(P.tile), 0);

    // ---- status bar ------------------------------------------------------
    setText(clock_, m.clock);
    lv_obj_set_style_text_color(clock_, C(P.text), 0);
    if (np.showClockView) lv_obj_add_flag(clock_, LV_OBJ_FLAG_HIDDEN); // big clock is on screen
    else lv_obj_clear_flag(clock_, LV_OBJ_FLAG_HIDDEN);

    char sw[40];
    if (offline) snprintf(sw, sizeof(sw), LV_SYMBOL_WARNING " %s", statusWord(m.link));
    else snprintf(sw, sizeof(sw), "%s", statusWord(m.link));
    setText(status_, sw);
    lv_obj_set_style_text_color(status_, C(offline ? P.amber : P.green), 0);
    lv_obj_update_layout(status_);
    int sx = (320 - (int)lv_obj_get_width(status_)) / 2 + (offline ? 0 : 6);
    lv_obj_set_x(status_, sx);
    if (offline) lv_obj_add_flag(statusDot_, LV_OBJ_FLAG_HIDDEN);
    else {
        lv_obj_clear_flag(statusDot_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_color(statusDot_, C(P.green), 0);
        lv_obj_set_pos(statusDot_, sx - 14, 8);
    }

    // ---- now-playing strip -----------------------------------------------
    lv_obj_t* hideList[] = { nowApp_, nowTitle_, nowIcon_, nowState_, offSub_, bigClock_, bigDate_, bigNothing_ };
    for (lv_obj_t* o : hideList) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    nowDash_.on = false;
    solidFrame(nowTile_, 0, 0);
    lv_obj_set_style_bg_color(nowTile_, C(P.tile), 0);

    if (np.offline) {
        lv_obj_set_size(nowTile_, 312, 44);
        lv_obj_clear_flag(nowTitle_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(nowTitle_, 10, 3);
        lv_obj_set_style_text_font(nowTitle_, &lv_font_montserrat_18, 0);
        lv_obj_set_size(nowTitle_, 296, 22);
        setText(nowTitle_, offlineHeadline(m.link));
        lv_obj_set_style_text_color(nowTitle_, C(P.text), 0);
        lv_obj_clear_flag(offSub_, LV_OBJ_FLAG_HIDDEN);
        setText(offSub_, offlineSubline(m.link));
        lv_obj_set_style_text_color(offSub_, C(P.sub), 0);
        lv_obj_set_style_bg_color(nowTile_, C(P.offFill), 0);
        nowDash_.on = true;
        nowDash_.color = P.grey;
    } else if (np.showClockView) {
        // With no weather configured the clock takes the whole row.
        int cw = m.haveWeather ? 206 : 312;
        lv_obj_set_size(nowTile_, cw, 104);
        lv_obj_set_width(bigClock_, cw);
        lv_obj_set_width(bigDate_, cw);
        lv_obj_set_width(bigNothing_, cw);
        lv_obj_clear_flag(bigClock_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(bigDate_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(bigNothing_, LV_OBJ_FLAG_HIDDEN);
        setText(bigClock_, m.clock);
        setText(bigDate_, m.date);
        setText(bigNothing_, "Nothing playing");
        lv_obj_set_style_text_color(bigClock_, C(P.text), 0);
        lv_obj_set_style_text_color(bigDate_, C(P.sub), 0);
        lv_obj_set_style_text_color(bigNothing_, C(P.sub), 0);
    } else {
        lv_obj_set_size(nowTile_, 312, 44);
        lv_obj_set_size(nowTitle_, 200, 22);
        lv_obj_clear_flag(nowIcon_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(nowState_, LV_OBJ_FLAG_HIDDEN);
        if (np.bigAppOnly) {
            lv_obj_clear_flag(nowTitle_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_text_font(nowTitle_, &lv_font_montserrat_22, 0);
            lv_obj_set_size(nowTitle_, 200, 28);
            lv_obj_set_pos(nowTitle_, 10, 8);
            setText(nowTitle_, np.appLine);
            lv_obj_set_style_text_color(nowTitle_, C(P.text), 0);
        } else {
            lv_obj_clear_flag(nowApp_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(nowTitle_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_text_font(nowTitle_, &lv_font_montserrat_18, 0);
            lv_obj_set_pos(nowTitle_, 10, 18);
            setText(nowApp_, np.appLine);
            lv_obj_set_style_text_color(nowApp_, C(P.sub), 0);
            setText(nowTitle_, np.titleLine);
            lv_obj_set_style_text_color(nowTitle_, C(P.text), 0);
        }
        if (!m.tvStateKnown) {
            setText(nowIcon_, "?");
            setText(nowState_, "Not sure");
            lv_obj_set_style_text_color(nowIcon_, C(P.amber), 0);
            lv_obj_set_style_text_color(nowState_, C(P.amber), 0);
            nowDash_.on = true;
            nowDash_.color = P.amber;
        } else if (m.play == Play::Paused) {
            setText(nowIcon_, LV_SYMBOL_PAUSE);
            setText(nowState_, "Paused");
            lv_obj_set_style_text_color(nowIcon_, C(P.amber), 0);
            lv_obj_set_style_text_color(nowState_, C(P.amber), 0);
        } else {
            setText(nowIcon_, LV_SYMBOL_PLAY);
            setText(nowState_, "Playing");
            lv_obj_set_style_text_color(nowIcon_, C(P.green), 0);
            lv_obj_set_style_text_color(nowState_, C(P.green), 0);
        }
    }
    lv_obj_invalidate(nowTile_);

    // Weather tile only in the nothing-playing view.
    if (np.showClockView && m.haveWeather) {
        lv_obj_clear_flag(wxTile_, LV_OBJ_FLAG_HIDDEN);
        char t[16];
        snprintf(t, sizeof(t), "%d F", m.tempF);
        setText(wxTemp_, t);
        setText(wxName_, "KC WEATHER");
        // Night: warm and dim like the rest (no bright teal or white).
        lv_obj_set_style_text_color(wxTemp_, C(m.night ? P.text : 0xFFFFFF), 0);
        lv_obj_set_style_text_color(wxName_, C(m.night ? P.sub : 0xFFFFFF), 0);
        lv_obj_set_style_bg_color(wxTile_, C(m.night ? 0x1E1812 : 0x0B4752), 0);
        if (wxIcon_) lv_obj_set_style_opa(wxIcon_, m.night ? LV_OPA_50 : LV_OPA_COVER, 0);
    } else {
        lv_obj_add_flag(wxTile_, LV_OBJ_FLAG_HIDDEN);
    }

    // ---- Back 10, Play/Pause, Skip ---------------------------------------
    bool tv = transportVisible(m) && !np.showClockView;
    for (Ctl c : { Ctl::Back10, Ctl::PlayPause, Ctl::Skip }) {
        Slot& s = slot(c);
        if (!tv) { lv_obj_add_flag(s.tile, LV_OBJ_FLAG_HIDDEN); continue; }
        lv_obj_clear_flag(s.tile, LV_OBJ_FLAG_HIDDEN);
        tintIcon(s.icon, s.icon2, s.icon3, P.text);
        lv_obj_set_style_text_color(s.label, C(P.text), 0);
        if (offline) {
            // dashed grey, dimmed, does nothing
            tintIcon(s.icon, s.icon2, s.icon3, P.sub);
            lv_obj_set_style_text_color(s.label, C(P.sub), 0);
            styleTile(s, P.offFill, 0, 0, true, P.grey);
        }
    }
    {   // Skip
        Slot& s = slot(Ctl::Skip);
        setText(s.icon, LV_SYMBOL_NEXT);
        setText(s.label, "Skip");
        if (tv && !offline) styleTile(s, P.tile, 0, 0, false, 0);
    }
    {   // Play / Pause
        Slot& s = slot(Ctl::PlayPause);
        bool pauseShown = playTileShowsPause(m) && !offline;
        setText(s.icon, pauseShown ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
        setText(s.label, !m.tvStateKnown && !offline ? "Play/Pause" : (pauseShown ? "Pause" : "Play"));
        if (tv && !offline) {
            if (m.playWaiting) {
                styleTile(s, P.play, P.amber, 2, false, 0);
                setText(s.label, "Waiting...");
            } else styleTile(s, P.play, 0, 0, false, 0);
        }
    }
    {   // Back 10
        Slot& s = slot(Ctl::Back10);
        if (tv && !offline) {
            switch (m.back10) {
                case Back10Look::Ready:
                    setText(s.label, "Back 10");
                    styleTile(s, P.tile, 0, 0, false, 0);
                    break;
                case Back10Look::Waiting:
                    setText(s.label, "Waiting...");
                    lv_obj_set_style_text_color(s.label, C(P.amber), 0);
                    styleTile(s, P.tile, P.amber, 2, false, 0);
                    break;
                case Back10Look::DidntWork:
                    setText(s.label, "Didn't work");
                    lv_obj_set_style_text_color(s.label, C(P.amber), 0);
                    tintIcon(s.icon, s.icon2, s.icon3, P.amber);
                    styleTile(s, P.tile, P.amber, 2, false, 0);
                    break;
                case Back10Look::NotInApp:
                case Back10Look::NotTested:
                    setText(s.label, m.back10 == Back10Look::NotInApp ? "Not in this app" : "Not tested yet");
                    lv_obj_set_style_text_color(s.label, C(P.sub), 0);
                    tintIcon(s.icon, s.icon2, s.icon3, P.sub);
                    styleTile(s, P.offFill, 0, 0, true, P.grey);
                    break;
            }
        } else if (tv) {
            setText(s.label, "Back 10");
        }
    }

    // ---- lights ----------------------------------------------------------
    for (int i = 0; i < LIGHT_COUNT; i++) renderLight(i, m, m.night);

    // ---- volume ----------------------------------------------------------
    for (Ctl c : { Ctl::VolDown, Ctl::VolUp }) {
        Slot& s = slot(c);
        lv_obj_set_style_text_color(s.icon, C(offline ? P.sub : P.text), 0);
        lv_obj_set_style_text_color(s.label, C(offline ? P.sub : P.text), 0);
        if (offline) styleTile(s, P.offFill, 0, 0, true, P.grey);
        else styleTile(s, P.tile, 0, 0, false, 0);
    }

    // ---- dots -------------------------------------------------------------
    lv_obj_set_style_bg_color(dots_[0], C(m.night ? P.amber : 0x2F81F7), 0);
    lv_obj_set_style_bg_color(dots_[1], C(m.night ? P.sub : 0x6B7585), 0);
    if (m.page == 1) {
        lv_obj_set_style_bg_color(dots_[0], C(m.night ? P.sub : 0x6B7585), 0);
        lv_obj_set_style_bg_color(dots_[1], C(m.night ? P.amber : 0x2F81F7), 0);
    }

    // Forced touch-down look (used by the simulator; real touches set it themselves).
    for (int i = 0; i < (int)Ctl::COUNT; i++) {
        if (slots_[i].tile && (int)m.pressed == i) lv_obj_add_state(slots_[i].tile, LV_STATE_PRESSED);
    }
    lv_obj_invalidate(root_);
}

void RoomRemoteView::destroy() {
    root_ = nullptr;
    for (auto& s : slots_) s = Slot();
    onTouch_ = nullptr;
}
