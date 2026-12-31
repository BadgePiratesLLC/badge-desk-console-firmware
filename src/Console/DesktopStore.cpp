#include "Console/DesktopStore.h"
#include "Console/DesktopCore.h"
#include "Console/DesktopView.h"
#include "Console/CardStore.h"
#include "Console/SleepManager.h"
#include "Console/AuthToken.h"
#include "Console/NetWatchdog.h"
#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <mbedtls/sha256.h>
#include "board_config.h"
#include <time.h>

namespace DesktopStore {
namespace {

// Same NVS pattern CardStore uses: one string value per slot, written whole.
class NvsStorage : public DesktopCore::Storage {
public:
    bool read(const char* key, std::string& out) override {
        Preferences p;
        if (!p.begin("desktops", true)) return false;
        bool has = p.isKey(key);
        if (has) out = p.getString(key, "").c_str();
        p.end();
        return has && !out.empty();
    }
    bool write(const char* key, const std::string& v) override {
        for (int attempt = 0; attempt < 2; attempt++) {
            Preferences p;
            if (!p.begin("desktops", false)) continue;
            size_t n = p.putString(key, v.c_str());
            p.end();
            if (n == v.size()) return true;
        }
        return false;
    }
    bool erase(const char* key) override {
        Preferences p;
        if (!p.begin("desktops", false)) return false;
        p.remove(key);
        p.end();
        return true;
    }
};

std::string sha256Hex(const std::string& d) {
    uint8_t out[32];
    mbedtls_sha256((const unsigned char*)d.data(), d.size(), out, 0);
    static const char* hx = "0123456789abcdef";
    std::string s;
    for (int i = 0; i < 32; i++) { s += hx[out[i] >> 4]; s += hx[out[i] & 15]; }
    return s;
}

NvsStorage storage;
DesktopCore::Core core(storage, sha256Hex);
uint32_t lastStartEpoch = 0;
DesktopView::View view;           // what the running desktop means on screen
uint32_t viewRevision = 0;        // revision `view` was built from = "applied"
uint32_t viewVer = 0;

// Make the running desktop the thing that is drawn: tiles/order/colours are
// read by CardApp through view(); display settings go to SleepManager (which
// persists them, so they survive a power cut). Runs at boot and after every
// commit / go back, so the reported "applied" revision is only ever set once
// this has really happened.
void applyCurrent(bool display = true) {
    DesktopView::View v;
    if (!DesktopView::parse(core.current().doc, core.current().revision, v)) return;
    if (v.managed && display) {
        if (v.brightness > 0) SleepManager::setBrightnessPercent((uint8_t)v.brightness, true);
        if (v.hasNight) SleepManager::setNightSchedule(v.nightEnabled, v.nightStart, v.nightEnd);
    }
    view = v;
    viewRevision = core.current().revision;
    viewVer++;
}

uint32_t nowEpoch() { time_t t = time(nullptr); return t > 1700000000 ? (uint32_t)t : 0; }

// A desktop never contains credentials: refuse any key that names one, at any depth.
bool looksSecret(const char* k) {
    String s(k); s.toLowerCase();
    return s.indexOf("token") >= 0 || s.indexOf("password") >= 0 || s.indexOf("passwd") >= 0 ||
           s.indexOf("secret") >= 0 || s.indexOf("apikey") >= 0 || s.indexOf("api_key") >= 0 ||
           s.indexOf("credential") >= 0 || s.indexOf("privatekey") >= 0;
}
bool hasSecret(JsonVariantConst v) {
    if (v.is<JsonObjectConst>()) {
        for (JsonPairConst kv : v.as<JsonObjectConst>()) {
            if (looksSecret(kv.key().c_str()) || hasSecret(kv.value())) return true;
        }
    } else if (v.is<JsonArrayConst>()) {
        for (JsonVariantConst e : v.as<JsonArrayConst>()) if (hasSecret(e)) return true;
    }
    return false;
}

// "Check it fits the console": name, kind, tiles <= 12 short strings, no secrets.
const char* checkFits(JsonVariantConst d) {
    if (!d.is<JsonObjectConst>()) return "desktop must be an object";
    const char* name = d["name"] | "";
    if (!name[0] || strlen(name) > 32) return "name must be 1-32 characters";
    const char* kind = d["kind"] | "";
    if (strcmp(kind, "Desk") != 0 && strcmp(kind, "Room Remote") != 0) return "kind must be Desk or Room Remote";
    if (!d["tiles"].is<JsonArrayConst>()) return "tiles must be a list";
    JsonArrayConst tiles = d["tiles"].as<JsonArrayConst>();
    if (tiles.size() > 12) return "does not fit: more than 12 tiles";
    for (JsonVariantConst t : tiles) {
        if (!t.is<const char*>() || strlen(t.as<const char*>()) >= 64) return "each tile must be an id under 64 characters";
    }
    if (hasSecret(d)) return "a desktop cannot contain tokens, passwords or keys";
    return nullptr;
}

std::string defaultDoc() {
    return "{\"cardOverrides\":{},\"display\":{},\"kind\":\"Desk\",\"name\":\"Desk\",\"tiles\":[]}";
}

// Ids of the tiles drawn right now, in drawn order (what the screen shows).
void shownIds(JsonArray out) {
    const char* ids[CardStore::MAX_CARDS]; int16_t ord[CardStore::MAX_CARDS]; int idx[CardStore::MAX_CARDS];
    size_t n = CardStore::count();
    for (size_t i = 0; i < n; i++) { const CardStore::Card* c = CardStore::at(i); ids[i] = c ? c->id : ""; ord[i] = c ? c->order : 0; }
    size_t k = DesktopView::arrange(view, ids, ord, n, idx);
    for (size_t i = 0; i < k; i++) out.add(ids[idx[i]]);
}

void sendJson(WebServer& s, int code, JsonDocument& doc) {
    String out; serializeJson(doc, out);
    s.send(code, "application/json", out);
}
void sendErr(WebServer& s, int code, const char* msg) {
    JsonDocument d; d["error"] = msg; sendJson(s, code, d);
}

void handleGet(WebServer& s) {
    NetWatchdog::noteRequestServed();
    if (!AuthToken::requireValid(s)) return;
    JsonDocument d;
    deserializeJson(d, core.current().doc.c_str());
    d["revision"] = core.current().revision;
    d["board"] = BOARD_NAME;
    d["lastStart"] = lastStartEpoch ? (long long)lastStartEpoch * 1000LL : 0;
    d["uptimeSeconds"] = millis() / 1000;
    d["appliedRevision"] = viewRevision;   // the console is SHOWING this revision
    shownIds(d["shownTiles"].to<JsonArray>());
    d["mac"] = WiFi.macAddress();
    if (core.canGoBack()) {
        JsonDocument p;
        deserializeJson(p, core.previous().doc.c_str());
        JsonObject po = d["previous"].to<JsonObject>();
        po["name"] = p["name"] | "";
        po["revision"] = core.previous().revision;
        po["at"] = core.previous().at ? (long long)core.previous().at * 1000LL : 0;
    } else {
        d["previous"] = nullptr;
    }
    sendJson(s, 200, d);
}

void handleStage(WebServer& s) {
    NetWatchdog::noteRequestServed();
    if (!AuthToken::requireValid(s)) return;
    JsonDocument body;
    if (deserializeJson(body, s.arg("plain")) || !body["desktop"].is<JsonObject>() ||
        !body["baseRevision"].is<uint32_t>() || !body["stageId"].is<const char*>()) {
        sendErr(s, 400, "need {desktop, baseRevision, stageId}");
        return;
    }
    if (const char* why = checkFits(body["desktop"])) { sendErr(s, 422, why); return; }
    std::string doc;
    serializeJson(body["desktop"], doc); // keys stay in the order the host sent (it sends them sorted)
    DesktopCore::Result r = core.stage(body["baseRevision"].as<uint32_t>(), body["stageId"].as<const char*>(), doc);
    if (r.status != 200) { sendErr(s, r.status, r.error.c_str()); return; }
    JsonDocument out;
    out["ok"] = true; out["stageId"] = body["stageId"].as<const char*>(); out["checksum"] = r.checksum.c_str();
    sendJson(s, 200, out);
}

void handleCommit(WebServer& s) {
    NetWatchdog::noteRequestServed();
    if (!AuthToken::requireValid(s)) return;
    JsonDocument body;
    if (deserializeJson(body, s.arg("plain")) || !body["stageId"].is<const char*>() || !body["checksum"].is<const char*>()) {
        sendErr(s, 400, "need {stageId, checksum}");
        return;
    }
    DesktopCore::Result r = core.commit(body["stageId"].as<const char*>(), body["checksum"].as<const char*>(), nowEpoch());
    if (r.status != 200) { sendErr(s, r.status, r.error.c_str()); return; }
    applyCurrent();
    JsonDocument out; out["ok"] = true; out["revision"] = r.revision;
    sendJson(s, 200, out);
}

void handleRollback(WebServer& s) {
    NetWatchdog::noteRequestServed();
    if (!AuthToken::requireValid(s)) return;
    DesktopCore::Result r = core.rollback(nowEpoch());
    if (r.status != 200) { sendErr(s, r.status, r.error.c_str()); return; }
    applyCurrent();
    JsonDocument out; out["ok"] = true; out["revision"] = r.revision;
    sendJson(s, 200, out);
}

} // namespace

void begin() {
    if (!core.begin(defaultDoc())) Serial.println("[desktop] storage failed; desktops unavailable");
    applyCurrent(false); // draw the stored desktop from the first frame (display settings are already persisted by SleepManager) after a power cut
    lastStartEpoch = 0; // set from the clock once NTP syncs (see addToDeviceJson)
}

void registerRoutes(WebServer& server) {
    server.on("/desktop", HTTP_GET, [&server]() { handleGet(server); });
    server.on("/desktop/stage", HTTP_POST, [&server]() { handleStage(server); });
    server.on("/desktop/commit", HTTP_POST, [&server]() { handleCommit(server); });
    server.on("/desktop/rollback", HTTP_POST, [&server]() { handleRollback(server); });
}

const char* name() {
    static char buf[40];
    JsonDocument d;
    deserializeJson(d, core.current().doc.c_str());
    snprintf(buf, sizeof(buf), "%s", (const char*)(d["name"] | ""));
    return buf;
}
uint32_t revision() { return core.current().revision; }
bool canGoBack() { return core.canGoBack(); }
bool goBack() {
    if (core.rollback(nowEpoch()).status != 200) return false;
    applyCurrent();
    return true;
}
const DesktopView::View& currentView() { return view; }
uint32_t viewVersion() { return viewVer; }
uint32_t appliedRevision() { return viewRevision; }



void addToDeviceJson(JsonDocument& resp) {
    if (!lastStartEpoch) {
        uint32_t n = nowEpoch();
        if (n) lastStartEpoch = n - millis() / 1000;
    }
    resp["desktop"] = name();
    resp["desktopRevision"] = core.current().revision;
    resp["desktopApplied"] = viewRevision;
    resp["board"] = BOARD_NAME;
    resp["lastStart"] = lastStartEpoch ? (long long)lastStartEpoch * 1000LL : 0;
    String mac = WiFi.macAddress(); mac.toLowerCase();
    resp["mac"] = mac;
}

} // namespace DesktopStore
