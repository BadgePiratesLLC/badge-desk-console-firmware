#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>
#include <map>

// What a stored desktop MEANS on screen (Nexus 799184b1). Arduino-free so the
// "what is drawn" decision is unit tested on the host
// (test/desktop_view_test.cpp): which cards show, in what order, in what
// colour, and which display settings apply. CardApp and SleepManager only
// consume the result.
namespace DesktopView {

struct View {
    // false = the factory default desktop that was never replaced: show every
    // card exactly as before (a console that has never been sent a desktop
    // must not go blank).
    bool managed = false;
    std::vector<std::string> tiles;            // ids in display order
    std::map<std::string, uint32_t> colors;    // id -> 0xRRGGBB
    int brightness = -1;                       // 1..100, -1 = leave as is
    bool hasNight = false;
    bool nightEnabled = false;
    uint8_t nightStart = 22, nightEnd = 7;
};

// Parses the desktop JSON text stored by DesktopStore. `revision` 1 with no
// tiles is the unmanaged default. False only if the text is not valid JSON.
bool parse(const std::string& doc, uint32_t revision, View& out);

// Which of the cards held by the console are drawn, and in which order.
// ids[i]/order[i] describe card i in store order. Writes card indices to
// `out` (capacity n) and returns how many. Unmanaged: every card, sorted by
// `order` (the behaviour before desktops). Managed: only cards named in
// tiles, in tiles order; tiles with no card pushed yet are skipped.
size_t arrange(const View& v, const char* const* ids, const int16_t* order, size_t n, int* out);

// Desktop colour override for a tile, if any.
bool colorFor(const View& v, const char* id, uint32_t& rgb);

} // namespace DesktopView
