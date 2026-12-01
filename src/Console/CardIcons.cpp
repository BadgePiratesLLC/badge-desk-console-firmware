#include "Console/CardIcons.h"
#include "QA/Menu.h" // LCD_GROUND — the football ball's outline ring (Nexus 7175f3fc)

namespace CardIcons {

namespace {

lv_obj_t* box(lv_obj_t* parent, lv_coord_t size) {
    lv_obj_t* b = lv_obj_create(parent);
    lv_obj_set_size(b, size, size);
    lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_radius(b, 0, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    return b;
}

// A plain lv_obj with radius=CIRCLE is a filled circle when w==h, or a
// "stadium" (fully-rounded) pill when w!=h — both shapes this icon set
// needs, no separate ellipse primitive required.
lv_obj_t* blob(lv_obj_t* parent, lv_coord_t w, lv_coord_t h, lv_color_t fg, bool filled) {
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_shadow_width(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    if (filled) {
        lv_obj_set_style_bg_color(o, fg, 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(o, 0, 0);
    } else {
        lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(o, 2, 0);
        lv_obj_set_style_border_color(o, fg, 0);
    }
    return o;
}

// A short filled rounded rectangle, used both as a straight "ray"/"lace"
// mark and, rotated about its own center (LVGL's default transform pivot),
// as a diagonal one — see sunIcon()'s four corner rays.
lv_obj_t* stroke(lv_obj_t* parent, lv_coord_t w, lv_coord_t h, lv_color_t fg) {
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, h / 2, 0);
    lv_obj_set_style_bg_color(o, fg, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_shadow_width(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

lv_obj_t* symbol(lv_obj_t* parent, const char* sym, lv_color_t fg, lv_coord_t boxSize) {
    lv_obj_t* lbl = lv_label_create(parent);
    lv_obj_set_style_text_color(lbl, fg, 0);
    lv_obj_set_style_text_font(lbl, boxSize >= 28 ? &lv_font_montserrat_28 : &lv_font_montserrat_14, 0);
    lv_label_set_text(lbl, sym);
    lv_obj_center(lbl);
    return lbl;
}

void sunIcon(lv_obj_t* b, lv_color_t fg, lv_coord_t size) {
    lv_coord_t sun = size * 5 / 10;
    lv_obj_t* core = blob(b, sun, sun, fg, true);
    lv_obj_center(core);

    lv_coord_t rayLen = size * 22 / 100;
    lv_coord_t rayThick = size >= 24 ? 3 : 2;

    // Four straight rays (no rotation needed) plus four diagonals (45°
    // rotation about the ray's own center) — eight rays total, the
    // simplest "sun" reading at icon scale.
    lv_obj_t* top = stroke(b, rayThick, rayLen, fg);
    lv_obj_align(top, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_t* bottom = stroke(b, rayThick, rayLen, fg);
    lv_obj_align(bottom, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_t* left = stroke(b, rayLen, rayThick, fg);
    lv_obj_align(left, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t* right = stroke(b, rayLen, rayThick, fg);
    lv_obj_align(right, LV_ALIGN_RIGHT_MID, 0, 0);

    const lv_align_t corners[4] = { LV_ALIGN_TOP_LEFT, LV_ALIGN_TOP_RIGHT, LV_ALIGN_BOTTOM_LEFT, LV_ALIGN_BOTTOM_RIGHT };
    for (lv_align_t c : corners) {
        lv_obj_t* diag = stroke(b, rayLen, rayThick, fg);
        lv_obj_align(diag, c, 0, 0);
        lv_obj_set_style_transform_rotation(diag, 450, 0); // 0.1-degree units
    }
}

void footballIcon(lv_obj_t* b, lv_color_t fg, lv_color_t bg, lv_coord_t size) {
    // Nexus 365ba2c6's seam+ticks-cut-into-a-pill idea was right but too
    // subtle at tile scale (Nexus 7175f3fc, Kevin: "a tiny white pill with
    // faint laces, unreadable at arm's length"). Three changes make the
    // same construction actually read as a football from across a desk:
    // a taller/rounder ball (was a near-flat 85x45 pill, now 80x58 — closer
    // to the mockup's oval), a dark ring around the ball the same way the
    // tile corner state-dot uses one (so a bright ball doesn't just blend
    // into an equally bright tile background), and seam/lace strokes scaled
    // up with size instead of a flat 2px that vanished at distance.
    lv_coord_t w = size * 80 / 100;
    lv_coord_t h = size * 58 / 100;
    lv_obj_t* ball = blob(b, w, h, fg, true);
    lv_obj_center(ball);
    lv_obj_set_style_border_width(ball, 1, 0);
    lv_obj_set_style_border_color(ball, LCD_GROUND, 0);
    lv_obj_set_style_border_opa(ball, LV_OPA_60, 0);

    lv_coord_t seamThick = size >= 24 ? 3 : 2;
    lv_coord_t seamLen = w * 55 / 100;
    lv_obj_t* seam = stroke(b, seamLen, seamThick, bg);
    lv_obj_center(seam);
    lv_coord_t tickLen = size >= 24 ? 7 : 5;
    for (int i = -1; i <= 1; i++) {
        lv_obj_t* tick = stroke(b, seamThick, tickLen, bg);
        lv_obj_align(tick, LV_ALIGN_CENTER, i * (seamLen / 3), 0);
    }
}

// NWS has dozens of condition codes but this icon set draws exactly one
// shape per sky state (Nexus 7175f3fc: "fix the icon mapping" — the badge
// only ever had a sun, so any non-clear reading showed nothing at all).
// A single puffy cloud (two overlapping blobs on a base) covers
// cloudy/partly-cloudy/overcast/fog/haze; rain and snow add marks under
// the same cloud shape rather than being drawn from scratch, so they read
// as "a cloud, but wet/snowy" instead of three unrelated icons.
void cloudBase(lv_obj_t* b, lv_color_t fg, lv_coord_t size, lv_coord_t liftY) {
    lv_coord_t bodyH = size * 34 / 100;
    lv_coord_t bodyW = size * 56 / 100;
    lv_obj_t* body = blob(b, bodyW, bodyH, fg, true);
    lv_obj_align(body, LV_ALIGN_CENTER, 0, liftY);

    lv_coord_t puffD = size * 34 / 100;
    lv_obj_t* puffL = blob(b, puffD, puffD, fg, true);
    lv_obj_align_to(puffL, body, LV_ALIGN_OUT_TOP_LEFT, puffD * 25 / 100, puffD * 55 / 100);
    lv_obj_t* puffR = blob(b, puffD * 85 / 100, puffD * 85 / 100, fg, true);
    lv_obj_align_to(puffR, body, LV_ALIGN_OUT_TOP_RIGHT, -(puffD * 50 / 100), puffD * 60 / 100);
}

void cloudyIcon(lv_obj_t* b, lv_color_t fg, lv_coord_t size) {
    cloudBase(b, fg, size, size * 4 / 100);
}

void rainIcon(lv_obj_t* b, lv_color_t fg, lv_coord_t size) {
    cloudBase(b, fg, size, -(size * 10 / 100));
    lv_coord_t dropLen = size * 18 / 100;
    lv_coord_t dropThick = size >= 24 ? 3 : 2;
    for (int i = -1; i <= 1; i++) {
        lv_obj_t* drop = stroke(b, dropThick, dropLen, fg);
        lv_obj_set_style_transform_rotation(drop, 150, 0); // slight slant, 0.1-degree units
        lv_obj_align(drop, LV_ALIGN_BOTTOM_MID, i * (size * 16 / 100), -(size * 2 / 100));
    }
}

void snowIcon(lv_obj_t* b, lv_color_t fg, lv_coord_t size) {
    cloudBase(b, fg, size, -(size * 10 / 100));
    lv_coord_t flakeD = size >= 24 ? 5 : 4;
    for (int i = -1; i <= 1; i++) {
        lv_obj_t* flake = blob(b, flakeD, flakeD, fg, true);
        lv_obj_align(flake, LV_ALIGN_BOTTOM_MID, i * (size * 16 / 100), -(size * 2 / 100));
    }
}

void stockIcon(lv_obj_t* b, lv_color_t fg, lv_coord_t size, bool up) {
    symbol(b, up ? LV_SYMBOL_UP : LV_SYMBOL_DOWN, fg, size);
}

void letterBadge(lv_obj_t* b, lv_color_t fg, lv_coord_t size, const char* letter) {
    lv_coord_t ring = size * 80 / 100;
    lv_obj_t* circle = blob(b, ring, ring, fg, false);
    lv_obj_center(circle);
    lv_obj_t* lbl = lv_label_create(b);
    lv_obj_set_style_text_color(lbl, fg, 0);
    lv_obj_set_style_text_font(lbl, size >= 28 ? &lv_font_montserrat_28 : &lv_font_montserrat_14, 0);
    lv_label_set_text(lbl, letter);
    lv_obj_center(lbl);
}

void homeIcon(lv_obj_t* b, lv_color_t fg, lv_coord_t size) {
    symbol(b, LV_SYMBOL_HOME, fg, size);
}

void lightbulbIcon(lv_obj_t* b, lv_color_t fg, lv_coord_t size) {
    lv_coord_t bulbSize = size * 55 / 100;
    lv_obj_t* bulb = blob(b, bulbSize, bulbSize, fg, true);
    lv_obj_align(bulb, LV_ALIGN_TOP_MID, 0, size * 5 / 100);

    lv_coord_t baseW = bulbSize * 45 / 100;
    lv_coord_t baseH = size * 14 / 100;
    lv_obj_t* base = lv_obj_create(b);
    lv_obj_set_size(base, baseW, baseH);
    lv_obj_set_style_radius(base, 1, 0);
    lv_obj_set_style_bg_color(base, fg, 0);
    lv_obj_set_style_bg_opa(base, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(base, 0, 0);
    lv_obj_set_style_shadow_width(base, 0, 0);
    lv_obj_set_style_pad_all(base, 0, 0);
    lv_obj_clear_flag(base, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(base, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align_to(base, bulb, LV_ALIGN_OUT_BOTTOM_MID, 0, 1);

    // Two thin filament/coil lines under the base.
    for (int i = 0; i < 2; i++) {
        lv_obj_t* coil = stroke(b, baseW * 70 / 100, 2, fg);
        lv_obj_align_to(coil, base, LV_ALIGN_OUT_BOTTOM_MID, 0, i * 3 + 1);
    }
}

} // namespace

void drawInto(lv_obj_t* host, CardStore::CardIcon icon, lv_color_t fg, lv_color_t bg, lv_coord_t boxSize) {
    switch (icon) {
        case CardStore::CardIcon::WeatherSunny:  sunIcon(host, fg, boxSize); break;
        case CardStore::CardIcon::WeatherCloudy: cloudyIcon(host, fg, boxSize); break;
        case CardStore::CardIcon::WeatherRain:   rainIcon(host, fg, boxSize); break;
        case CardStore::CardIcon::WeatherSnow:   snowIcon(host, fg, boxSize); break;
        case CardStore::CardIcon::Football:      footballIcon(host, fg, bg, boxSize); break;
        case CardStore::CardIcon::StockUp:      stockIcon(host, fg, boxSize, true); break;
        case CardStore::CardIcon::StockDown:    stockIcon(host, fg, boxSize, false); break;
        case CardStore::CardIcon::Anthropic:    letterBadge(host, fg, boxSize, "A"); break;
        case CardStore::CardIcon::OpenAI:       letterBadge(host, fg, boxSize, "O"); break;
        case CardStore::CardIcon::Home:         homeIcon(host, fg, boxSize); break;
        case CardStore::CardIcon::Lightbulb:    lightbulbIcon(host, fg, boxSize); break;
        default: break;
    }
}

lv_obj_t* create(lv_obj_t* parent, CardStore::CardIcon icon, lv_color_t fg, lv_color_t bg, lv_coord_t boxSize) {
    if (icon == CardStore::CardIcon::None) return nullptr;
    lv_obj_t* b = box(parent, boxSize);
    drawInto(b, icon, fg, bg, boxSize);
    return b;
}

} // namespace CardIcons
