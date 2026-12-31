#include "Console/HomeScreenPickerView.h"
#include <string.h>

using namespace RoomRemoteCore;

namespace {

lv_color_t C(uint32_t h) { return lv_color_hex(h); }

void plain(lv_obj_t* o) {
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_shadow_width(o, 0, 0);
    lv_obj_set_style_radius(o, 0, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
}

lv_obj_t* rect(lv_obj_t* parent, int x, int y, int w, int h, uint32_t color, int radius = 2) {
    lv_obj_t* r = lv_obj_create(parent);
    plain(r);
    lv_obj_set_pos(r, x, y);
    lv_obj_set_size(r, w, h);
    lv_obj_set_style_radius(r, radius, 0);
    lv_obj_set_style_bg_color(r, C(color), 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    return r;
}

lv_obj_t* label(lv_obj_t* parent, const lv_font_t* f, uint32_t color, int x, int y, int w, const char* text,
                lv_text_align_t align = LV_TEXT_ALIGN_LEFT) {
    lv_obj_t* l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, C(color), 0);
    lv_obj_set_style_text_align(l, align, 0);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_text(l, text);
    return l;
}

// Small drawing of each layout, like Kare's picture.
void miniTvRoom(lv_obj_t* p, int ox, int oy) {
    rect(p, ox, oy, 86, 64, 0x000000, 3);
    rect(p, ox + 3, oy + 3, 80, 10, 0x1F232B);
    rect(p, ox + 3, oy + 16, 24, 14, 0x1F232B);
    rect(p, ox + 31, oy + 16, 24, 14, 0x2F8FE8);
    rect(p, ox + 59, oy + 16, 24, 14, 0x1F232B);
    rect(p, ox + 3, oy + 33, 24, 12, 0x6A4217);
    rect(p, ox + 31, oy + 33, 24, 12, 0x1F232B);
    rect(p, ox + 59, oy + 33, 24, 12, 0x1F232B);
    rect(p, ox + 3, oy + 48, 24, 12, 0x1F232B);
    rect(p, ox + 31, oy + 48, 24, 12, 0x1F232B);
}
void miniClassic(lv_obj_t* p, int ox, int oy) {
    rect(p, ox, oy, 86, 64, 0x000000, 3);
    const uint32_t colors[9] = { 0x1F232B, 0x2AA3C4, 0x1F232B, 0x1F232B, 0xD6333F, 0x7B4FD6, 0x1F232B, 0x1F232B, 0x1F232B };
    for (int i = 0; i < 9; i++)
        rect(p, ox + 3 + (i % 3) * 27, oy + 3 + (i / 3) * 20, 24, 17, colors[i]);
}

} // namespace

void HomeScreenPickerView::cardEvent(lv_event_t* e) {
    Card* c = (Card*)lv_event_get_user_data(e);
    if (!c || !c->owner || !c->owner->onChoose_) return;
    c->owner->onChoose_(c->which, c->owner->user_);
}

void HomeScreenPickerView::backEvent(lv_event_t* e) {
    HomeScreenPickerView* self = (HomeScreenPickerView*)lv_event_get_user_data(e);
    if (self && self->onBack_) self->onBack_(self->user_);
}

void HomeScreenPickerView::build(lv_obj_t* parent, HomeScreen current, ChooseFn onChoose, BackFn onBack, void* user) {
    onChoose_ = onChoose;
    onBack_ = onBack;
    user_ = user;
    current_ = current;

    lv_obj_t* root = lv_obj_create(parent);
    plain(root);
    lv_obj_set_size(root, 320, 240);
    lv_obj_set_pos(root, 0, 0);
    lv_obj_set_style_bg_color(root, C(0x121417), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);

    // Header: back arrow + title (same chrome as Settings: whole bar is the back button)
    lv_obj_t* bar = lv_obj_create(root);
    plain(bar);
    lv_obj_set_size(bar, 320, 40);
    lv_obj_set_style_bg_color(bar, C(0x1F242B), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(bar, backEvent, LV_EVENT_CLICKED, this);
    label(bar, &lv_font_montserrat_22, 0xE9ECEF, 12, 8, 24, LV_SYMBOL_LEFT);
    label(bar, &lv_font_montserrat_22, 0xE9ECEF, 44, 8, 240, "Home screen");

    const struct { HomeScreen which; int x; const char* name; } defs[2] = {
        { HomeScreen::TvRoom, 8, "TV Room remote" }, { HomeScreen::Classic, 164, "Classic tiles" } };
    for (int i = 0; i < 2; i++) {
        Card& c = cards_[i];
        c.which = defs[i].which;
        c.owner = this;
        lv_obj_t* t = lv_obj_create(root);
        plain(t);
        c.tile = t;
        lv_obj_set_pos(t, defs[i].x, 52);
        lv_obj_set_size(t, 148, 134);
        lv_obj_set_style_radius(t, 10, 0);
        lv_obj_set_style_bg_color(t, C(0x1F242B), 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(t, cardEvent, LV_EVENT_CLICKED, &c);
        if (defs[i].which == HomeScreen::TvRoom) miniTvRoom(t, 31, 8);
        else miniClassic(t, 31, 8);
        label(t, &lv_font_montserrat_14, 0xE9ECEF, 0, 82, 148, defs[i].name, LV_TEXT_ALIGN_CENTER);
        c.sub = label(t, &lv_font_montserrat_12, 0x9AA6B8, 0, 106, 148, "", LV_TEXT_ALIGN_CENTER);
    }
    label(root, &lv_font_montserrat_12, 0x9AA6B8, 8, 196, 304, "Tap a choice. It changes right away.");
    paint();
}

void HomeScreenPickerView::paint() {
    for (Card& c : cards_) {
        if (!c.tile) continue;
        bool inUse = c.which == current_;
        lv_obj_set_style_border_color(c.tile, C(0x2F81F7), 0);
        // Border is always 3 px (transparent when not in use) so the card contents do not shift.
        lv_obj_set_style_border_width(c.tile, 3, 0);
        lv_obj_set_style_border_opa(c.tile, inUse ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_label_set_text(c.sub, inUse ? "In use now" : (c.which == HomeScreen::Classic ? "Your old layout" : "For the TV room"));
        lv_obj_set_style_text_color(c.sub, C(inUse ? 0x2F81F7 : 0x9AA6B8), 0);
    }
}

void HomeScreenPickerView::setCurrent(HomeScreen current) {
    current_ = current;
    paint();
}

void HomeScreenPickerView::destroy() {
    for (Card& c : cards_) c = Card();
    onChoose_ = nullptr;
    onBack_ = nullptr;
}
