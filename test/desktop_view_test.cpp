// g++ -std=c++17 -I include -I .pio/libdeps/desk_console/ArduinoJson/src -o /tmp/dv test/desktop_view_test.cpp src/Console/DesktopView.cpp && /tmp/dv
#include "Console/DesktopView.h"
#include <cstdio>
using namespace DesktopView;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

int main() {
    const char* ids[] = {"a", "b", "c", "d"};
    int16_t order[] = {3, 1, 2, 0};
    int out[4];
    View v;
    // factory default: everything, sorted by order
    CHECK(parse("{\"cardOverrides\":{},\"display\":{},\"kind\":\"Desk\",\"name\":\"Desk\",\"tiles\":[]}", 1, v));
    CHECK(!v.managed);
    size_t k = arrange(v, ids, order, 4, out);
    CHECK(k == 4 && out[0] == 3 && out[1] == 1 && out[2] == 2 && out[3] == 0);
    // sent desktop: only its tiles, in its order; unknown tile skipped; removed light gone
    CHECK(parse("{\"name\":\"Office Desk\",\"kind\":\"Desk\",\"tiles\":[\"c\",\"zz\",\"a\"],"
                "\"cardOverrides\":{\"a\":{\"color\":\"#FF8800\"},\"c\":{\"color\":\"bad\"}},"
                "\"display\":{\"brightness\":40,\"nightMode\":{\"enabled\":true,\"startHour\":23,\"endHour\":6}}}", 2, v));
    CHECK(v.managed);
    k = arrange(v, ids, order, 4, out);
    CHECK(k == 2 && out[0] == 2 && out[1] == 0);
    uint32_t rgb = 0;
    CHECK(colorFor(v, "a", rgb) && rgb == 0xFF8800);
    CHECK(!colorFor(v, "c", rgb));   // malformed colour ignored
    CHECK(!colorFor(v, "b", rgb));
    CHECK(v.brightness == 40 && v.hasNight && v.nightEnabled && v.nightStart == 23 && v.nightEnd == 6);
    // brightness null / out of range = leave alone
    CHECK(parse("{\"tiles\":[\"a\"],\"display\":{\"brightness\":null}}", 3, v));
    CHECK(v.brightness == -1 && !v.hasNight);
    CHECK(parse("{\"tiles\":[\"a\"],\"display\":{\"brightness\":500}}", 3, v) && v.brightness == -1);
    // an intentionally empty sent desktop (revision > 1) shows nothing
    CHECK(parse("{\"tiles\":[]}", 4, v) && v.managed && arrange(v, ids, order, 4, out) == 0);
    // go back to the factory one is revision-gated: rev 1 + tiles => managed
    CHECK(parse("{\"tiles\":[\"b\"]}", 1, v) && v.managed && arrange(v, ids, order, 4, out) == 1 && out[0] == 1);
    CHECK(!parse("not json", 5, v));
    std::printf(failures ? "FAILED %d\n" : "ALL PASS\n", failures);
    return failures ? 1 : 0;
}
