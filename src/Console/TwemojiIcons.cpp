#include "Console/TwemojiIcons.h"
#include <string.h>

// lookup() itself lives in the GENERATED TwemojiIconData.cpp (data + table);
// this file is the hand-written dispatch layer CardApp.cpp actually calls.

namespace TwemojiIcons {

namespace {

// Reuses CardStore::cardIconToString()'s existing wire vocabulary ("football",
// "weather-rain", ...) as the lookup key instead of a second parallel name
// table — one less place for the two to drift. Lightbulb is the one
// exception: it's a single CardIcon with two Twemoji assets, selected by the
// already-resolved on/off reading the caller passed in (see TwemojiIcons.h).
const char* keyFor(CardStore::CardIcon icon, bool lightOn, char* scratch, size_t scratchLen) {
    if (icon == CardStore::CardIcon::Lightbulb) {
        strncpy(scratch, lightOn ? "lightbulb.on" : "lightbulb.off", scratchLen - 1);
        scratch[scratchLen - 1] = '\0';
        return scratch;
    }
    return CardStore::cardIconToString(icon);
}

} // namespace

bool has(CardStore::CardIcon icon) {
    switch (icon) {
        case CardStore::CardIcon::None:
        case CardStore::CardIcon::Anthropic:
        case CardStore::CardIcon::OpenAI:
            return false;
        default:
            break;
    }
    char scratch[16];
    return lookup(keyFor(icon, true, scratch, sizeof(scratch))) != nullptr;
}

lv_obj_t* create(lv_obj_t* parent, CardStore::CardIcon icon, bool lightOn, lv_coord_t boxSize) {
    if (!has(icon)) return nullptr;
    lv_obj_t* host = lv_obj_create(parent);
    lv_obj_set_size(host, boxSize, boxSize);
    lv_obj_set_style_bg_opa(host, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(host, 0, 0);
    lv_obj_set_style_radius(host, 0, 0);
    lv_obj_set_style_shadow_width(host, 0, 0);
    lv_obj_set_style_pad_all(host, 0, 0);
    lv_obj_clear_flag(host, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(host, LV_OBJ_FLAG_SCROLLABLE);
    drawInto(host, icon, lightOn, boxSize);
    return host;
}

void drawInto(lv_obj_t* host, CardStore::CardIcon icon, bool lightOn, lv_coord_t boxSize) {
    char scratch[16];
    const lv_image_dsc_t* dsc = lookup(keyFor(icon, lightOn, scratch, sizeof(scratch)));
    if (!dsc) return;
    lv_obj_t* img = lv_image_create(host);
    lv_image_set_src(img, dsc);
    if (dsc->header.w > 0 && boxSize != (lv_coord_t)dsc->header.w) {
        lv_image_set_scale(img, (uint32_t)boxSize * 256u / dsc->header.w);
    }
    lv_obj_center(img);
}

} // namespace TwemojiIcons
