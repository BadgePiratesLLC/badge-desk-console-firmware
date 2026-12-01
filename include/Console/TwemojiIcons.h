#pragma once
#include <lvgl.h>
#include "Console/CardStore.h"

// Full-colour Twemoji bitmap icons for the desk console (Nexus ed8273ef).
// Supersedes CardIcons.h's vector set for every icon Jared/Kevin's mockup
// spec'd by name (weather, football/basketball/baseball/hockey, stock
// up/down, home, clock, lightbulb) — CardIcons.h stays in place only for
// Anthropic/OpenAI, which this ticket never touched.
//
// Data (RGB565A8 byte arrays + lv_image_dsc_t table) lives in the GENERATED
// src/Console/TwemojiIconData.cpp — regenerate via
// `python3 tools/gen_twemoji_icons.py` after editing docs/IconMap.json,
// never by hand. See README.md for the Twemoji CC-BY 4.0 attribution this
// data carries.
namespace TwemojiIcons {

// Raw lookup by the same wire-vocabulary key CardStore::cardIconToString()
// uses (e.g. "football", "weather-rain"), plus the two lightbulb variants
// "lightbulb.on" / "lightbulb.off" which have no CardIcon of their own —
// Lightbulb is one CardIcon, state-selected at render time. Returns nullptr
// if `key` isn't in the generated table.
const lv_image_dsc_t* lookup(const char* key);

// True if `icon` has a Twemoji bitmap (i.e. render() will draw something
// other than nothing). False for None/Anthropic/OpenAI — callers fall back
// to CardIcons::create()/drawInto() for those.
bool has(CardStore::CardIcon icon);

// Builds an lv_image sized boxSize x boxSize, centered, under `parent`.
// `lightOn` only matters for CardIcon::Lightbulb (ignored otherwise) — it's
// the already-resolved on/off reading (card.state == CardState::Ok), not a
// raw state enum, so this module doesn't need to know CardState's mapping.
// Returns nullptr if `icon` has no bitmap (callers check has() first, or
// accept the nullptr and skip the icon slot).
lv_obj_t* create(lv_obj_t* parent, CardStore::CardIcon icon, bool lightOn, lv_coord_t boxSize);

// Redraws into an already-sized, already-placed `host` (e.g. one previously
// returned by create()) — same create()/drawInto() split as CardIcons.h, for
// the same reason (CardApp's tap feedback swaps the icon out and back in
// place without disturbing its position in the parent's flex order). Caller
// must lv_obj_clean(host) first if it isn't already empty.
void drawInto(lv_obj_t* host, CardStore::CardIcon icon, bool lightOn, lv_coord_t boxSize);

} // namespace TwemojiIcons
