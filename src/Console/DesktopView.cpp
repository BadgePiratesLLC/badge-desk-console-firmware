#include "Console/DesktopView.h"
#include <ArduinoJson.h>
#include <string.h>
#include <stdlib.h>

namespace DesktopView {

static bool hex6(const char* s, uint32_t& out) {
    if (!s) return false;
    if (*s == '#') s++;
    if (strlen(s) != 6) return false;
    char* end = nullptr;
    unsigned long v = strtoul(s, &end, 16);
    if (!end || *end) return false;
    out = (uint32_t)v;
    return true;
}

bool parse(const std::string& doc, uint32_t revision, View& out) {
    out = View();
    JsonDocument d;
    if (deserializeJson(d, doc.c_str())) return false;
    JsonArrayConst tiles = d["tiles"].as<JsonArrayConst>();
    for (JsonVariantConst t : tiles) {
        if (t.is<const char*>()) out.tiles.push_back(t.as<const char*>());
    }
    out.managed = revision > 1 || !out.tiles.empty();
    JsonObjectConst ov = d["cardOverrides"].as<JsonObjectConst>();
    for (JsonPairConst kv : ov) {
        uint32_t rgb;
        if (hex6(kv.value()["color"] | (const char*)nullptr, rgb)) out.colors[kv.key().c_str()] = rgb;
    }
    JsonVariantConst disp = d["display"];
    if (disp["brightness"].is<int>()) {
        int b = disp["brightness"].as<int>();
        if (b >= 1 && b <= 100) out.brightness = b;
    }
    JsonVariantConst nm = disp["nightMode"];
    if (nm.is<JsonObjectConst>()) {
        int s = nm["startHour"] | 22, e = nm["endHour"] | 7;
        if (s >= 0 && s <= 23 && e >= 0 && e <= 23) {
            out.hasNight = true;
            out.nightEnabled = nm["enabled"] | false;
            out.nightStart = (uint8_t)s;
            out.nightEnd = (uint8_t)e;
        }
    }
    return true;
}

size_t arrange(const View& v, const char* const* ids, const int16_t* order, size_t n, int* out) {
    size_t k = 0;
    if (!v.managed) {
        for (size_t i = 0; i < n; i++) out[k++] = (int)i;
        for (size_t i = 1; i < k; i++) { // insertion sort by `order`, stable
            int key = out[i];
            size_t j = i;
            while (j > 0 && order[out[j - 1]] > order[key]) { out[j] = out[j - 1]; j--; }
            out[j] = key;
        }
        return k;
    }
    for (const std::string& t : v.tiles) {
        for (size_t i = 0; i < n && k < n; i++) {
            if (ids[i] && t == ids[i]) { out[k++] = (int)i; break; }
        }
    }
    return k;
}

bool colorFor(const View& v, const char* id, uint32_t& rgb) {
    if (!v.managed || !id) return false;
    auto it = v.colors.find(id);
    if (it == v.colors.end()) return false;
    rgb = it->second;
    return true;
}

} // namespace DesktopView
