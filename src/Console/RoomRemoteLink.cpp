#include "Console/RoomRemoteLink.h"
#include "Console/HomeAssistantClient.h"
#include "Console/UsageServer.h"
#include "Console/AuthToken.h"
#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <freertos/FreeRTOS.h>
#include <string.h>

using namespace RoomRemoteCore;

namespace RoomRemoteLink {

namespace {

constexpr size_t ID_LEN = 48;
constexpr const char* kNamespace = "rr_cfg";
constexpr const char* kKeyCfg = "cfg";
constexpr uint32_t REFRESH_MS = 25000;

// Defaults. The TV entities are the ones Gilfoyle's setup creates for the TV
// room Fire TV Stick (agent-repo runbooks/network/tv-room-fire-tv-adb.md;
// NOT media_player.firestick_tv_room, which is the kitchen stick). The three
// lights come from the HA entity baseline and the TV-room button automation.
// Any of them can be changed with POST /rr-config without a new build.
struct Entities {
    char media[ID_LEN]  = "media_player.tv_room_fire_tv";
    char volume[ID_LEN] = "media_player.tv_room_fire_tv";
    char remote[ID_LEN] = "remote.tv_room_fire_tv";
    char light[LIGHT_COUNT][ID_LEN] = { "switch.tv_room_tvroomlights", "switch.tvroomlamp", "light.stairs_stairs" };
};

struct Cache {
    bool mediaValid = false;
    char state[16] = "";
    char app[24] = "";
    char title[64] = "";
    int32_t positionS = -1;
    uint32_t positionAtMs = 0;
    uint32_t mediaAtMs = 0;
    Light light[LIGHT_COUNT] = { Light::Unknown, Light::Unknown, Light::Unknown };
};

portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
Entities ent;        // written by the HTTP handler and begin(), read under mux
Cache cache;         // written on the worker task, read on the UI task
uint32_t lastRefreshMs = 0;
bool wasConnected = false;

void copyStr(char* dst, size_t n, const char* src) {
    if (!n) return;
    if (!src) { dst[0] = '\0'; return; }
    strncpy(dst, src, n - 1);
    dst[n - 1] = '\0';
}

Entities entitiesCopy() {
    Entities e;
    portENTER_CRITICAL(&mux);
    e = ent;
    portEXIT_CRITICAL(&mux);
    return e;
}

void save() {
    Entities e = entitiesCopy();
    JsonDocument doc;
    doc["media"] = e.media;
    doc["volume"] = e.volume;
    doc["remote"] = e.remote;
    JsonArray a = doc["lights"].to<JsonArray>();
    for (int i = 0; i < LIGHT_COUNT; i++) a.add(e.light[i]);
    String out;
    serializeJson(doc, out);
    Preferences p;
    p.begin(kNamespace, false);
    p.putString(kKeyCfg, out);
    p.end();
}

void load() {
    Preferences p;
    p.begin(kNamespace, true);
    String s = p.getString(kKeyCfg, "");
    p.end();
    if (s.isEmpty()) return;
    JsonDocument doc;
    if (deserializeJson(doc, s)) return;
    Entities e;
    copyStr(e.media, ID_LEN, doc["media"] | e.media);
    copyStr(e.volume, ID_LEN, doc["volume"] | e.volume);
    copyStr(e.remote, ID_LEN, doc["remote"] | e.remote);
    int i = 0;
    for (JsonVariantConst v : doc["lights"].as<JsonArrayConst>()) {
        if (i >= LIGHT_COUNT) break;
        copyStr(e.light[i], ID_LEN, v | e.light[i]);
        i++;
    }
    portENTER_CRITICAL(&mux);
    ent = e;
    portEXIT_CRITICAL(&mux);
}

void registerWatch();

Light lightFromState(const char* st) {
    if (!strcmp(st, "on")) return Light::On;
    if (!strcmp(st, "off")) return Light::Off;
    return Light::Unknown;
}

// Applies one {"state","attributes":{...}} object to the cache. Worker task.
void applyState(const char* entityId, JsonObjectConst ns) {
    Entities e = entitiesCopy();
    const char* st = ns["state"] | "";
    uint32_t now = millis();
    portENTER_CRITICAL(&mux);
    if (!strcmp(entityId, e.media)) {
        cache.mediaValid = true;
        cache.mediaAtMs = now;
        copyStr(cache.state, sizeof(cache.state), st);
        JsonObjectConst at = ns["attributes"];
        // androidtv reports the foreground app as app_name (or only app_id on
        // some builds); keep the last good name when HA omits it.
        const char* app = at["app_name"] | "";
        if (!app[0]) app = at["app_id"] | "";
        copyStr(cache.app, sizeof(cache.app), app);
        copyStr(cache.title, sizeof(cache.title), at["media_title"] | "");
        if (at["media_position"].is<int>() || at["media_position"].is<float>()) {
            cache.positionS = (int32_t)(at["media_position"].as<float>());
            cache.positionAtMs = now;
        } else {
            cache.positionS = -1;
        }
    }
    for (int i = 0; i < LIGHT_COUNT; i++) {
        if (!strcmp(entityId, e.light[i])) cache.light[i] = lightFromState(st);
    }
    portEXIT_CRITICAL(&mux);
}

void onState(const char* entityId, JsonObjectConst ns) { applyState(entityId, ns); }

void registerWatch() {
    Entities e = entitiesCopy();
    const char* ids[1 + LIGHT_COUNT] = { e.media, e.light[0], e.light[1], e.light[2] };
    HomeAssistantClient::setExtraWatch(ids, 1 + LIGHT_COUNT, onState);
}

void readOne(const char* entityId) {
    JsonDocument doc;
    if (HomeAssistantClient::restGetState(entityId, doc)) applyState(entityId, doc.as<JsonObjectConst>());
}

void readAll() {
    Entities e = entitiesCopy();
    readOne(e.media);
    for (int i = 0; i < LIGHT_COUNT; i++) readOne(e.light[i]);
}

bool validId(const char* s) {
    return s && s[0] && strlen(s) < ID_LEN && strchr(s, '.') != nullptr;
}

void handleConfigPost() {
    WebServer& server = UsageServer::httpServer();
    if (server.method() != HTTP_POST) { server.send(405, "text/plain", "POST only"); return; }
    if (!AuthToken::requireValid(server)) return;
    JsonDocument doc;
    if (deserializeJson(doc, server.arg("plain"))) { server.send(400, "text/plain", "bad json"); return; }
    Entities e = entitiesCopy();
    const char* keys[3] = { "media", "volume", "remote" };
    char* dst[3] = { e.media, e.volume, e.remote };
    for (int k = 0; k < 3; k++) {
        if (doc[keys[k]].isNull()) continue;
        const char* v = doc[keys[k]] | "";
        if (!validId(v)) { server.send(400, "text/plain", String("bad entity id for ") + keys[k]); return; }
        copyStr(dst[k], ID_LEN, v);
    }
    if (!doc["lights"].isNull()) {
        JsonArrayConst a = doc["lights"].as<JsonArrayConst>();
        if (a.size() != LIGHT_COUNT) { server.send(400, "text/plain", "lights needs exactly 3 entity ids"); return; }
        int i = 0;
        for (JsonVariantConst v : a) {
            const char* id = v | "";
            if (!validId(id)) { server.send(400, "text/plain", "bad light entity id"); return; }
            copyStr(e.light[i++], ID_LEN, id);
        }
    }
    portENTER_CRITICAL(&mux);
    ent = e;
    cache = Cache();   // old entity's state must not be shown for the new one
    portEXIT_CRITICAL(&mux);
    save();
    registerWatch();
    lastRefreshMs = 0; // re-read soon
    server.send(200, "text/plain", "ok");
}

const char* lightWord(Light l) { return l == Light::On ? "on" : (l == Light::Off ? "off" : "unknown"); }

void handleStatusGet() {
    WebServer& server = UsageServer::httpServer();
    if (!AuthToken::requireValid(server)) return;
    Entities e = entitiesCopy();
    RemoteModel m;
    snapshot(m);
    JsonDocument doc;
    doc["haConfigured"] = HomeAssistantClient::configured();
    doc["haConnected"] = HomeAssistantClient::connected();
    doc["status"] = statusWord(m.link);
    doc["media"] = e.media;
    doc["volume"] = e.volume;
    doc["remote"] = e.remote;
    doc["tvState"] = m.play == Play::Playing ? "playing" : (m.play == Play::Paused ? "paused" : "idle");
    doc["app"] = m.app;
    doc["title"] = m.title;
    doc["positionS"] = positionNowS();
    JsonArray a = doc["lights"].to<JsonArray>();
    for (int i = 0; i < LIGHT_COUNT; i++) {
        JsonObject o = a.add<JsonObject>();
        o["entity"] = e.light[i];
        o["state"] = lightWord(m.lights[i]);
    }
    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
}

bool callMedia(const char* service, const char* entityId) {
    String body = String("{\"entity_id\":\"") + entityId + "\"}";
    return HomeAssistantClient::postService("media_player", service, body.c_str());
}

bool doBack10() {
    Entities e = entitiesCopy();
    char app[24];
    int pos;
    portENTER_CRITICAL(&mux);
    copyStr(app, sizeof(app), cache.app);
    portEXIT_CRITICAL(&mux);
    pos = positionNowS();
    Back10Entry entry = back10EntryForApp(app);
    switch (entry.method) {
        case Back10Method::Seek: {
            if (pos < 0) return false; // cannot compute where to seek to
            int target = pos > 10 ? pos - 10 : 0;
            JsonDocument d;
            d["entity_id"] = e.media;
            d["seek_position"] = target;
            String body;
            serializeJson(d, body);
            return HomeAssistantClient::postService("media_player", "media_seek", body.c_str());
        }
        case Back10Method::Key: {
            if (!entry.key || !entry.key[0]) return false;
            JsonDocument d;
            d["entity_id"] = e.remote;
            d["command"] = entry.key;
            String body;
            serializeJson(d, body);
            return HomeAssistantClient::postService("remote", "send_command", body.c_str());
        }
        default:
            return false; // NotTested / Unsupported: send nothing at a real TV
    }
}

} // namespace

void begin() {
    load();
    UsageServer::httpServer().on("/rr-config", HTTP_POST, handleConfigPost);
    UsageServer::httpServer().on("/rr-status", HTTP_GET, handleStatusGet);
    registerWatch();
}

void loop() {
    bool conn = HomeAssistantClient::connected();
    uint32_t now = millis();
    if (conn && (!wasConnected || now - lastRefreshMs >= REFRESH_MS)) {
        readAll();
        lastRefreshMs = millis();
    }
    wasConnected = conn;
}

bool perform(Action a) {
    Entities e = entitiesCopy();
    bool ok = false;
    switch (a) {
        case Action::PlayPause: ok = callMedia("media_play_pause", e.media); if (ok) readOne(e.media); break;
        case Action::Skip:      ok = callMedia("media_next_track", e.media); if (ok) readOne(e.media); break;
        case Action::VolUp:     ok = callMedia("volume_up", e.volume); break;
        case Action::VolDown:   ok = callMedia("volume_down", e.volume); break;
        case Action::Light0:
        case Action::Light1:
        case Action::Light2: {
            int i = (int)a - (int)Action::Light0;
            String body = String("{\"entity_id\":\"") + e.light[i] + "\"}";
            ok = HomeAssistantClient::postService("homeassistant", "toggle", body.c_str());
            if (ok) readOne(e.light[i]);
            break;
        }
        case Action::Back10:    ok = doBack10(); break;
        case Action::RefreshMedia: readOne(e.media); ok = true; break;
    }
    Serial.printf("[rr] action %d -> %s\n", (int)a, ok ? "ok" : "no");
    return ok;
}

void snapshot(RemoteModel& m) {
    Cache c;
    portENTER_CRITICAL(&mux);
    c = cache;
    portEXIT_CRITICAL(&mux);

    if (WiFi.status() != WL_CONNECTED) m.link = Link::NoWifi;
    else if (HomeAssistantClient::configured() && HomeAssistantClient::connected()) m.link = Link::Ok;
    else m.link = Link::NoHa;

    for (int i = 0; i < LIGHT_COUNT; i++) m.lights[i] = c.light[i];

    m.tvStateKnown = true;
    m.app[0] = '\0';
    m.title[0] = '\0';
    m.play = Play::Idle;
    if (!c.mediaValid) return;

    bool unavailable = !strcmp(c.state, "unavailable") || !strcmp(c.state, "unknown");
    if (!strcmp(c.state, "playing")) m.play = Play::Playing;
    else if (!strcmp(c.state, "paused")) m.play = Play::Paused;
    else if (unavailable && c.app[0]) { m.play = Play::Paused; m.tvStateKnown = false; }
    else m.play = Play::Idle; // idle / standby / off / home screen
    if (m.play != Play::Idle) {
        copyStr(m.app, sizeof(m.app), c.app);
        copyStr(m.title, sizeof(m.title), c.title);
    }
}

int positionNowS() {
    Cache c;
    portENTER_CRITICAL(&mux);
    c = cache;
    portEXIT_CRITICAL(&mux);
    if (c.positionS < 0) return -1;
    int extra = !strcmp(c.state, "playing") ? (int)((millis() - c.positionAtMs) / 1000) : 0;
    return c.positionS + extra;
}

void clearPersisted() {
    Preferences p;
    p.begin(kNamespace, false);
    p.clear();
    p.end();
    portENTER_CRITICAL(&mux);
    ent = Entities();
    cache = Cache();
    portEXIT_CRITICAL(&mux);
}

} // namespace RoomRemoteLink
