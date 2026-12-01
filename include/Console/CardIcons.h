#pragma once
#include <lvgl.h>
#include "Console/CardStore.h"

// Vector icons for the desk console tile grid (Nexus 4ea60fad), built from
// plain lv_obj/lv_label primitives — circles, rounded rects, and built-in
// LVGL glyphs (LV_SYMBOL_*) — never a bitmap asset. "Our own icons only, no
// Elgato artwork" (ticket AC) is trivially true of shapes drawn in code; it
// also means no image decoder, no flash-image asset pipeline, and no
// lv_line point-array lifetime to manage across screen rebuilds — every
// element here is a normal child lv_obj, freed the same way the rest of a
// screen's tree already is (lv_obj_clean()/lv_obj_del() on the parent).
namespace CardIcons {

// Builds the icon centered in a boxSize x boxSize transparent container
// under `parent` and returns it. `fg` is the one foreground color used for
// every stroke/fill in the icon — callers pass the tile's ink color so the
// icon reads against whatever the tile's background color is. `bg` is the
// tile's own background color, the one place this set needs a second tone
// (Nexus 365ba2c6: the football's laces are cut into the fg-filled ball in
// `bg`, the only way to tell "a ball with laces" apart from "a plain pill"
// without a second asset color). Returns nullptr (builds nothing) for
// CardIcon::None — callers decide whether that means "skip the icon slot"
// or "leave a blank space", it's not this function's call.
lv_obj_t* create(lv_obj_t* parent, CardStore::CardIcon icon, lv_color_t fg, lv_color_t bg, lv_coord_t boxSize);

// Draws straight into an already-sized, already-placed `host` (e.g. one
// previously returned by create()) instead of making a new box. Used to
// redraw an icon in place after transient feedback (CardApp's grid button
// tiles swap to a checkmark/X and back) without disturbing the icon's
// position in its parent's flex order — only create() ever creates boxes;
// everything else reuses one. Caller must lv_obj_clean(host) first if it
// isn't already empty.
void drawInto(lv_obj_t* host, CardStore::CardIcon icon, lv_color_t fg, lv_color_t bg, lv_coord_t boxSize);

} // namespace CardIcons
