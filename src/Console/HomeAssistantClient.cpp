#include "Console/HomeAssistantClient.h"
#include "Console/UsageServer.h"
#include "Console/AuthToken.h"
#include "Hardware/ResetLog.h"
#include <Arduino.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <WebSocketsClient.h>
#include <HTTPClient.h>
#include <WiFiClient.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <string.h>

namespace HomeAssistantClient {

namespace {

constexpr const char* kNamespace = "ha_cfg";
constexpr const char* kKeyCfg = "cfg";

String haHost;
uint16_t haPort = 8123;
String haToken;
WatchedEntity entities[MAX_ENTITIES];
size_t entityCount = 0;

// Nexus ae06dfe9 (Codex PR #18 P1): handleHaConfigPost() used to mutate
// haHost/haPort/haToken/entities/entityCount and call wsClient.disconnect()
// directly from the UI/HTTP task while ActionWorker's task concurrently
// reads/writes that exact same state via loop()/handleTap() — a config
// change landing mid-snapshot could hand fetchEntityState() a torn
// entities[] array, or race wsClient.disconnect() against the
// WebSocketsClient internals' own reconnect, the same shape of bug
// 453b2f9b fixed for the outer retry loop. The handler now only parses/
// validates the POST body (no shared state touched) and queues the
// result for ActionWorker's task to apply via pumpConfigRequests() —
// same "one task owns this state" principle as de310768's action routing.
struct ConfigRequest {
    char host[64];
    uint16_t port;
    char token[256];
    WatchedEntity entities[MAX_ENTITIES];
    size_t entityCount;
};
QueueHandle_t configRequestQueue = nullptr;
QueueHandle_t configResultQueue = nullptr; // holds a single bool

// Plain ws:// / http://, never TLS — Jared's 14:59 ruling: HA is LAN-local,
// so paying mbedTLS's RAM cost here would be strictly worse than the (a)
// keyless feeds, which at least have no LAN-local alternative. This
// boundary is deliberate and must never be relaxed to "just add
// setInsecure() like the feeds do" — unlike those feeds, every request
// here carries the long-lived access token.
WebSocketsClient wsClient;

enum class LinkState { Disconnected, Connecting, Connected };
LinkState linkState = LinkState::Disconnected;

uint32_t nextAttemptMs = 0;
uint32_t backoffMs = 1000;
constexpr uint32_t BACKOFF_MAX_MS = 30000;
uint32_t nextMsgId = 1;

uint32_t lastSnapshotMs = 0;
// Must stay comfortably ahead of SNAPSHOT_INTERVAL_MS, or a perfectly
// healthy, just-slow-to-re-snapshot link would flicker a card to "stale"
// on its own ttlSeconds clock even though HomeAssistantClient::connected()
// is true the whole time.
constexpr uint32_t SNAPSHOT_INTERVAL_MS = 25000;
constexpr uint32_t CARD_TTL_SECONDS = 60;

// Nexus ae06dfe9 (Codex PR #13 P1): snapshotAllWatched() used to fetch
// every watched entity synchronously in one loop() call. ActionWorker's
// task runs HomeAssistantClient::loop() every HA_PUMP_INTERVAL_MS between
// checking its tap queue, so a 12-entity batch at a 2s HTTP timeout each
// could hold that task for up to ~24s — long enough to stall a queued
// button tap behind a day's worth of HA GETs. One entity now advances per
// loop() call instead, and lastSnapshotMs is stamped on completion (not
// start) so a slow pass can't make the next one due immediately.
bool snapshotInProgress = false;
size_t snapshotCursor = 0;

// Room Remote extra watch (Nexus 3844dcbc): see setExtraWatch() in the header.
portMUX_TYPE extraMux = portMUX_INITIALIZER_UNLOCKED;
char extraIds[MAX_EXTRA][WatchedEntity::ID_LEN];
size_t extraCount = 0;
ExtraStateFn extraFn = nullptr;

bool isExtra(const char* entityId, ExtraStateFn& fnOut) {
    bool hit = false;
    portENTER_CRITICAL(&extraMux);
    for (size_t i = 0; i < extraCount; i++) {
        if (strcmp(extraIds[i], entityId) == 0) { hit = true; fnOut = extraFn; break; }
    }
    portEXIT_CRITICAL(&extraMux);
    return hit && fnOut;
}

void buildExtraFilter(JsonVariant f) {
    f["state"] = true;
    JsonObject a = f["attributes"].to<JsonObject>();
    a["friendly_name"] = true;
    a["app_name"] = true;
    a["app_id"] = true;
    a["media_title"] = true;
    a["media_position"] = true;
    a["media_position_updated_at"] = true;
    a["media_duration"] = true;
}

uint32_t capMs(uint32_t v, uint32_t cap) { return v > cap ? cap : v; }

void copyStr(char* dst, size_t dstLen, const char* src) {
    if (!src) { dst[0] = '\0'; return; }
    strncpy(dst, src, dstLen - 1);
    dst[dstLen - 1] = '\0';
}

const WatchedEntity* findEntity(const char* entityId) {
    if (!entityId) return nullptr;
    for (size_t i = 0; i < entityCount; i++) {
        if (strcmp(entities[i].entityId, entityId) == 0) return &entities[i];
    }
    return nullptr;
}

// Nexus cbadc3da: /ha-config's `icon` field is optional (this route is a
// raw-JSON interim stand-in for an on-badge wizard, per its own comment
// above) and a WatchedEntity whose caller left it out silently rendered as
// CardIcon::None — a tile with a title and nothing else (the ACCENT/
// scene.office_accent_lights defect this ticket traces to here). Inferring
// a sensible default from the entity id's own domain means a toggle-able
// entity always shows *some* icon even when whoever called /ha-config
// forgot to set one, the same way the host-side homeassistant.mjs plugin
// never lets its button card go iconless.
CardStore::CardIcon defaultIconForDomain(const char* entityId) {
    if (!strncmp(entityId, "light.", 6) || !strncmp(entityId, "switch.", 7)
        || !strncmp(entityId, "input_boolean.", 14) || !strncmp(entityId, "scene.", 6)
        || !strncmp(entityId, "script.", 7)) {
        return CardStore::CardIcon::Lightbulb;
    }
    return CardStore::CardIcon::None;
}

// scene/script have no "toggle" service; everything else this badge is
// told to watch (light/switch/fan/input_boolean/cover/...) does, via HA's
// generic homeassistant.toggle, which covers all of those domains with
// one call shape instead of a per-domain table.
bool domainServiceFor(const char* entityId, const char*& outDomain, const char*& outService) {
    const char* dot = strchr(entityId, '.');
    if (!dot) return false;
    size_t domainLen = dot - entityId;
    if (domainLen == 5 && strncmp(entityId, "scene", 5) == 0) {
        outDomain = "scene"; outService = "turn_on"; return true;
    }
    if (domainLen == 6 && strncmp(entityId, "script", 6) == 0) {
        outDomain = "script"; outService = "turn_on"; return true;
    }
    outDomain = "homeassistant"; outService = "toggle";
    return true;
}

void saveConfig() {
    JsonDocument doc;
    doc["host"] = haHost;
    doc["port"] = haPort;
    doc["token"] = haToken;
    JsonArray arr = doc["entities"].to<JsonArray>();
    for (size_t i = 0; i < entityCount; i++) {
        JsonObject o = arr.add<JsonObject>();
        o["id"] = entities[i].entityId;
        o["title"] = entities[i].title;
        o["icon"] = CardStore::cardIconToString(entities[i].icon);
        o["order"] = entities[i].order;
    }
    String out;
    serializeJson(doc, out);

    Preferences prefs;
    prefs.begin(kNamespace, false);
    prefs.putString(kKeyCfg, out);
    prefs.end();
}

void loadConfig() {
    Preferences prefs;
    prefs.begin(kNamespace, true);
    String stored = prefs.getString(kKeyCfg, "");
    prefs.end();
    if (stored.isEmpty()) return;

    JsonDocument doc;
    if (deserializeJson(doc, stored)) return; // corrupt/old blob — start unconfigured, not crashed

    haHost = doc["host"] | "";
    haPort = doc["port"] | 8123;
    haToken = doc["token"] | "";

    entityCount = 0;
    for (JsonObjectConst o : doc["entities"].as<JsonArrayConst>()) {
        if (entityCount >= MAX_ENTITIES) break;
        WatchedEntity& w = entities[entityCount];
        copyStr(w.entityId, WatchedEntity::ID_LEN, o["id"] | "");
        copyStr(w.title, WatchedEntity::TITLE_LEN, o["title"] | "");
        const char* iconStr = o["icon"] | "none";
        w.icon = strcmp(iconStr, "none") == 0
            ? defaultIconForDomain(w.entityId)
            : CardStore::cardIconFromString(iconStr);
        // Falls back to insertion position for a blob written before this
        // field existed (Nexus 3d4086d4) — same "unset" story as every
        // other optional field this loader has ever grown.
        w.order = o["order"] | (int16_t)entityCount;
        entityCount++;
    }
}

CardStore::CardState stateToCardState(const char* state) {
    if (!strcmp(state, "on")) return CardStore::CardState::Ok;
    if (!strcmp(state, "off")) return CardStore::CardState::Neutral;
    if (!strcmp(state, "unavailable") || !strcmp(state, "unknown")) return CardStore::CardState::Err;
    return CardStore::CardState::Neutral; // sensors etc. — value itself carries the meaning, not the dot
}

bool isSceneEntity(const char* entityId) {
    return strncmp(entityId, "scene.", 6) == 0;
}

// HA numeric sensor states arrive as full-precision float strings (e.g.
// "67.4509994506836") that blow past VALUE_LEN and get silently truncated
// to "67.450999450" (Gilfoyle's 07bf457 review). Round to one decimal, or
// to a bare integer when the value has none, same as a human would read
// the sensor off a thermostat. Returns false for anything that isn't a
// pure number (on/off, device-class strings, timestamps) so those still
// pass through unchanged.
bool formatNumericState(const char* raw, char* out, size_t outLen) {
    if (!raw || !raw[0]) return false;
    char* end = nullptr;
    double v = strtod(raw, &end);
    if (end == raw || *end != '\0') return false;
    long long rounded = (long long)v;
    if (v == (double)rounded) snprintf(out, outLen, "%lld", rounded);
    else snprintf(out, outLen, "%.1f", v);
    return true;
}

// Same struct, same ttlSeconds/isExpired() staleness math, same CardApp
// renderer as a host-pushed card (Nexus 7c9c1a15) — this is the "HA
// entities become CardStore::upsert() calls" design from the 15:02Z
// comment, now actually wired up.
void upsertEntityCard(const WatchedEntity& w, const char* state, const char* unit) {
    CardStore::Card c;
    copyStr(c.id, CardStore::Card::ID_LEN, w.entityId);
    copyStr(c.title, CardStore::Card::TITLE_LEN, w.title[0] ? w.title : w.entityId);

    // A scene's "state" is just the ISO timestamp it was last activated at
    // — not a value worth showing on the tile (Gilfoyle's 07bf457 review).
    bool isScene = isSceneEntity(w.entityId);
    char numBuf[CardStore::Card::VALUE_LEN];
    if (isScene) {
        c.value[0] = '\0';
    } else if (formatNumericState(state, numBuf, sizeof(numBuf))) {
        copyStr(c.value, CardStore::Card::VALUE_LEN, numBuf);
    } else if (!strcmp(state, "on") || !strcmp(state, "off")) {
        // Nexus cbadc3da: the host-side homeassistant.mjs plugin's own
        // button card already uppercases on/off (see its matching
        // comment) — this direct path was passing HA's raw lowercase
        // state straight through, so the SAME kind of entity showed
        // "off" here and "OFF" there depending on which path happened to
        // own its card id. Everything that isn't plain on/off (a cover's
        // "open"/"closed", a sensor's text state) still passes through
        // unchanged, same as the host plugin.
        copyStr(c.value, CardStore::Card::VALUE_LEN, !strcmp(state, "on") ? "ON" : "OFF");
    } else {
        copyStr(c.value, CardStore::Card::VALUE_LEN, state);
    }
    copyStr(c.unit, CardStore::Card::UNIT_LEN, isScene ? "" : unit);
    c.icon = w.icon;
    c.state = stateToCardState(state);
    const char* unusedDomain; const char* unusedService;
    c.type = domainServiceFor(w.entityId, unusedDomain, unusedService)
        ? CardStore::CardType::Button : CardStore::CardType::Info;
    c.order = w.order;
    c.ttlSeconds = CARD_TTL_SECONDS;
    c.receivedAtMs = millis();
    if (!CardStore::upsert(c)) {
        // CardStore::upsert() now evicts to make room, so this should be
        // unreachable — kept as a loud signal in case that ever changes.
        Serial.printf("[ha] upsert failed for id=%s (unexpected - CardStore should evict)\n", w.entityId);
    }
}

// GET /api/states/<entity_id> — one entity, every time, regardless of how
// many entities exist in the whole HA install. Deliberately NOT the
// WS get_states command: that returns the ENTIRE install's state array in
// one frame, which on a no-PSRAM N16 would make the single biggest inbound
// payload this firmware ever handles scale with a stranger's HA instance
// size instead of with this badge's own MAX_ENTITIES=12 watch-list.
// Filtered + streamed straight off the HTTPClient response body, same
// bounded-DOM-memory approach as (a)'s ESPN mitigation, for the same
// reason: a single entity's `attributes` can still run large (e.g. a
// weather entity's forecast array).
bool fetchEntityState(const WatchedEntity& w) {
    ResetLog::ActionScope resetLogScope("ha:fetch-entity"); // Nexus b6e31c9b
    WiFiClient client;
    HTTPClient http;
    String url = String("http://") + haHost + ":" + haPort + "/api/states/" + w.entityId;
    if (!http.begin(client, url)) return false;
    http.addHeader("Authorization", "Bearer " + haToken);
    // Nexus de310768: 2s, down from 3s, per the ticket's "timeouts of 2s
    // or less" — this runs on ActionWorker's task, never the UI task. The
    // snapshot pass below only calls this once per loop() tick now (Nexus
    // ae06dfe9), but a slow HA can still delay the next tap's own queue
    // turn on that same task by up to this ceiling.
    http.setConnectTimeout(2000);
    http.setTimeout(2000);

    int code = http.GET();
    if (code != 200) {
        Serial.printf("[ha] GET /api/states/%s -> HTTP %d\n", w.entityId, code);
        http.end();
        return false;
    }

    JsonDocument filter;
    filter["state"] = true;
    filter["attributes"]["friendly_name"] = true;
    filter["attributes"]["unit_of_measurement"] = true;
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
    http.end();
    if (err) {
        Serial.printf("[ha] GET /api/states/%s: bad json (%s)\n", w.entityId, err.c_str());
        return false;
    }

    upsertEntityCard(w, doc["state"] | "", doc["attributes"]["unit_of_measurement"] | "");
    return true;
}

// Starts (or restarts) a spread snapshot pass; loop() below advances it
// one entity per call. Safe to call again while a pass is already in
// progress — just restarts the cursor rather than running two passes.
void startSnapshotAllWatched() {
    snapshotInProgress = true;
    snapshotCursor = 0;
}

bool callService(const char* svcDomain, const char* svc, const char* entityId) {
    ResetLog::ActionScope resetLogScope("ha:call-service"); // Nexus b6e31c9b
    WiFiClient client;
    HTTPClient http;
    String url = String("http://") + haHost + ":" + haPort + "/api/services/" + svcDomain + "/" + svc;
    if (!http.begin(client, url)) return false;
    http.addHeader("Authorization", "Bearer " + haToken);
    http.addHeader("Content-Type", "application/json");
    http.setConnectTimeout(2000); // Nexus de310768: 2s, down from 3s
    http.setTimeout(2000);

    String body = String("{\"entity_id\":\"") + entityId + "\"}";
    int code = http.POST(body);
    http.end();
    bool ok = code >= 200 && code < 300;
    Serial.printf("[ha] %s.%s(%s) -> HTTP %d (%s)\n", svcDomain, svc, entityId, code, ok ? "ok" : "failed");
    return ok;
}

void sendAuthFrame() {
    JsonDocument doc;
    doc["type"] = "auth";
    doc["access_token"] = haToken;
    String out;
    serializeJson(doc, out);
    wsClient.sendTXT(out);
}

void onAuthOk() {
    linkState = LinkState::Connected;
    backoffMs = 1000; // only reset on a REAL success — a flapping link should still back off
    Serial.printf("[ha] authed to %s:%u, subscribing to state_changed\n", haHost.c_str(), haPort);

    JsonDocument doc;
    doc["id"] = nextMsgId++;
    doc["type"] = "subscribe_events";
    doc["event_type"] = "state_changed";
    String out;
    serializeJson(doc, out);
    wsClient.sendTXT(out);

    startSnapshotAllWatched();
}

void onAuthInvalid() {
    Serial.printf("[ha] auth_invalid — the configured token was rejected, check /ha-config\n");
    wsClient.disconnect();
    linkState = LinkState::Disconnected;
    // A bad token won't start working by retrying fast; park at the
    // ceiling rather than grinding HA's auth log every second until
    // someone fixes the config.
    backoffMs = BACKOFF_MAX_MS;
    nextAttemptMs = millis() + backoffMs;
}

// entity_id/state/attributes.{friendly_name,unit_of_measurement} only —
// filtered the same way fetchEntityState() filters its REST response, so
// one pathological entity's attribute blob (e.g. a weather entity's
// forecast array) can't blow the DOM past a few bytes regardless of what
// HA sends.
void handleStateChangedEvent(const char* payload, size_t length) {
    JsonDocument filter;
    filter["event"]["data"]["entity_id"] = true;
    filter["event"]["data"]["new_state"]["state"] = true;
    filter["event"]["data"]["new_state"]["attributes"]["unit_of_measurement"] = true;
    JsonDocument doc;
    if (deserializeJson(doc, payload, length, DeserializationOption::Filter(filter))) return;

    JsonObjectConst data = doc["event"]["data"];
    const char* entityId = data["entity_id"] | "";

    // Room Remote entities: re-parse the same in-RAM frame with the wider
    // attribute filter (never an unfiltered parse) and hand it over.
    ExtraStateFn extra = nullptr;
    if (isExtra(entityId, extra)) {
        JsonDocument wide;
        buildExtraFilter(wide["event"]["data"]["new_state"]);
        wide["event"]["data"]["entity_id"] = true;
        JsonDocument full;
        if (!deserializeJson(full, payload, length, DeserializationOption::Filter(wide))) {
            extra(entityId, full["event"]["data"]["new_state"].as<JsonObjectConst>());
        }
    }

    const WatchedEntity* w = findEntity(entityId);
    if (!w) return; // not something this badge was told to show

    JsonObjectConst newState = data["new_state"];
    upsertEntityCard(*w, newState["state"] | "", newState["attributes"]["unit_of_measurement"] | "");
}

// Every inbound frame is first parsed with a type-only filter (bounded
// regardless of frame size) to decide which branch to take, then — only
// for "event" — re-parsed with the fuller filter above. Two filtered
// parses of the same already-in-RAM buffer, never one unfiltered one.
void handleTextFrame(const char* payload, size_t length) {
    JsonDocument typeFilter;
    typeFilter["type"] = true;
    JsonDocument typeDoc;
    if (deserializeJson(typeDoc, payload, length, DeserializationOption::Filter(typeFilter))) return;
    const char* type = typeDoc["type"] | "";

    if (!strcmp(type, "auth_required")) sendAuthFrame();
    else if (!strcmp(type, "auth_ok")) onAuthOk();
    else if (!strcmp(type, "auth_invalid")) onAuthInvalid();
    else if (!strcmp(type, "event")) handleStateChangedEvent(payload, length);
    // "result" (the subscribe_events ack) and anything else: nothing to do.
}

void onWsEvent(WStype_t type, uint8_t* payload, size_t length) {
    switch (type) {
        case WStype_CONNECTED:
            Serial.printf("[ha] ws connected to %s:%u, awaiting auth_required\n", haHost.c_str(), haPort);
            break;
        case WStype_DISCONNECTED:
            Serial.printf("[ha] ws disconnected\n");
            linkState = LinkState::Disconnected;
            break;
        case WStype_TEXT:
            handleTextFrame(reinterpret_cast<const char*>(payload), length);
            break;
        case WStype_ERROR:
            Serial.printf("[ha] ws error\n");
            break;
        default:
            break;
    }
}

// Only ever called from ActionWorker's task (pumpConfigRequests(), below)
// — the exclusive writer of haHost/haPort/haToken/entities/entityCount/
// wsClient, same task that reads all of it in loop()/handleTap().
void applyConfigRequest(const ConfigRequest& req) {
    // Nexus cbadc3da: snapshotted BEFORE the watch list is replaced below,
    // so an entity dropped from this POST (Kevin re-pointing which
    // entities the badge watches directly, same as the host-side feeds'
    // own reconfigure path) gets its CardStore card explicitly removed
    // instead of sitting there forever as a duplicate/ghost tile next to
    // whatever replaced it — this store persists across reboots via NVS
    // (Nexus 06dd5936), so an orphaned id never ages out on its own.
    char droppedIds[MAX_ENTITIES][WatchedEntity::ID_LEN];
    size_t droppedCount = 0;
    for (size_t i = 0; i < entityCount; i++) {
        bool stillWatched = false;
        for (size_t j = 0; j < req.entityCount; j++) {
            if (!strcmp(entities[i].entityId, req.entities[j].entityId)) { stillWatched = true; break; }
        }
        if (!stillWatched) copyStr(droppedIds[droppedCount++], WatchedEntity::ID_LEN, entities[i].entityId);
    }

    haHost = req.host;
    haPort = req.port;
    haToken = req.token;
    entityCount = req.entityCount;
    for (size_t i = 0; i < req.entityCount; i++) entities[i] = req.entities[i];
    saveConfig();

    for (size_t i = 0; i < droppedCount; i++) {
        CardStore::remove(droppedIds[i]);
        Serial.printf("[ha] dropped from watch list, removed stale card id=%s\n", droppedIds[i]);
    }

    // New host/token/watch-list — drop any live session rather than let
    // one that authed under the old config keep running under the new
    // one's identity.
    wsClient.disconnect();
    linkState = LinkState::Disconnected;
    backoffMs = 1000;
    nextAttemptMs = millis();
}

void handleHaConfigPost() {
    WebServer& server = UsageServer::httpServer();
    if (server.method() != HTTP_POST) {
        server.send(405, "text/plain", "POST only");
        return;
    }
    // Same shared device token that gates /cards — proves LAN access plus
    // physical possession of the badge (the token was never shown to a
    // human raw since 2.2.2, see AuthToken.h), not a second secret to
    // manage. This route is an interim stand-in for item 3's on-badge
    // config page, not a separate trust boundary.
    if (!AuthToken::requireValid(server)) return;

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, server.arg("plain"));
    if (err) {
        server.send(400, "text/plain", "bad json");
        return;
    }

    const char* host = doc["host"] | "";
    const char* token = doc["token"] | "";
    if (!host[0] || !token[0]) {
        server.send(400, "text/plain", "\"host\" and \"token\" are required");
        return;
    }
    ConfigRequest req;
    if (strlen(host) >= sizeof(req.host)) {
        server.send(400, "text/plain", "host too long (max " + String(sizeof(req.host) - 1) + ")");
        return;
    }
    if (strlen(token) >= sizeof(req.token)) {
        server.send(400, "text/plain", "token too long (max " + String(sizeof(req.token) - 1) + ")");
        return;
    }

    JsonArrayConst entitiesIn = doc["entities"].as<JsonArrayConst>();
    if (entitiesIn.size() > MAX_ENTITIES) {
        server.send(400, "text/plain", "too many entities (max 12 — matches CardStore::MAX_CARDS)");
        return;
    }

    WatchedEntity newEntities[MAX_ENTITIES];
    size_t n = 0;
    for (JsonObjectConst o : entitiesIn) {
        const char* id = o["id"] | "";
        if (!id[0]) continue;
        // Reject rather than silently truncate (Gilfoyle's 07bf457 review):
        // a truncated id never matches HA's real entity_id, so the card
        // would sit stale forever with no error visible anywhere but here.
        if (strlen(id) >= WatchedEntity::ID_LEN) {
            server.send(400, "text/plain", "entity id too long (max " + String(WatchedEntity::ID_LEN - 1) + "): " + id);
            return;
        }
        WatchedEntity& w = newEntities[n];
        copyStr(w.entityId, WatchedEntity::ID_LEN, id);
        copyStr(w.title, WatchedEntity::TITLE_LEN, o["title"] | id);
        const char* iconStr = o["icon"] | "none";
        w.icon = strcmp(iconStr, "none") == 0
            ? defaultIconForDomain(w.entityId)
            : CardStore::cardIconFromString(iconStr);
        // A full /ha-config POST replaces the whole watch list, so position
        // in THIS POST's array is the new order — same as it always
        // implicitly was before `order` existed. Anyone wanting to reorder
        // without a full reconfigure uses /ha-config/reorder instead.
        w.order = (int16_t)n;
        n++;
    }

    req.port = (uint16_t)(doc["port"] | 8123);
    copyStr(req.host, sizeof(req.host), host);
    copyStr(req.token, sizeof(req.token), token);
    req.entityCount = n;
    for (size_t i = 0; i < n; i++) req.entities[i] = newEntities[i];

    xQueueReset(configResultQueue);
    if (xQueueSend(configRequestQueue, &req, 0) != pdTRUE) {
        server.send(503, "text/plain", "a config change is already in progress, try again");
        return;
    }
    bool applied = false;
    if (xQueueReceive(configResultQueue, &applied, pdMS_TO_TICKS(3000)) != pdTRUE) {
        server.send(504, "text/plain", "timed out applying config");
        return;
    }
    server.send(200, "text/plain", "ok");
}

// Pushes a changed order straight onto the matching live CardStore card,
// if one currently exists, so a reorder shows up immediately instead of
// waiting for the next SNAPSHOT_INTERVAL_MS re-snapshot — same
// find-by-id-then-upsert-a-copy approach handleHaStatusGet() already uses
// to read a card back.
void applyOrderToLiveCard(const char* entityId, int16_t order) {
    for (size_t j = 0; j < CardStore::count(); j++) {
        const CardStore::Card* cand = CardStore::at(j);
        if (cand && strcmp(cand->id, entityId) == 0) {
            CardStore::Card updated = *cand;
            updated.order = order;
            CardStore::upsert(updated);
            return;
        }
    }
}

// POST /ha-config/reorder — Nexus 3d4086d4 item 6: the app's own Cards list
// (host's /api/cards/reorder) has no owning plugin to relay a move
// through for the badge's three own HA-direct cards (ACCENT/BOOKSHELF/
// OFFICE TEMP — see a82205d6/8ae4f10f), so the host calls this directly
// instead, same shared device token as /ha-config//ha-status, carrying the
// exact {"moves":[{"id","order"}, ...]} shape UsageServer's /tile-move
// already uses for the host-mediated path. Persisted into entities[]
// (NVS via saveConfig()) so the order survives a reboot, same as the
// watch-list itself.
void handleHaConfigReorderPost() {
    WebServer& server = UsageServer::httpServer();
    if (server.method() != HTTP_POST) {
        server.send(405, "text/plain", "POST only");
        return;
    }
    if (!AuthToken::requireValid(server)) return;

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, server.arg("plain"));
    if (err || !doc["moves"].is<JsonArray>() || doc["moves"].as<JsonArray>().size() == 0) {
        server.send(400, "text/plain", "bad json: need {\"moves\":[{\"id\",\"order\"}, ...]}");
        return;
    }

    // Validate every move before applying any of them — a half-applied
    // reorder because move 3 of 5 named an id this badge doesn't watch
    // would be worse than rejecting the whole batch up front.
    for (JsonVariant m : doc["moves"].as<JsonArray>()) {
        const char* id = m["id"] | "";
        if (!id[0] || !findEntity(id)) {
            server.send(400, "text/plain", String("not a watched entity: ") + id);
            return;
        }
    }

    for (JsonVariant m : doc["moves"].as<JsonArray>()) {
        const char* id = m["id"] | "";
        int16_t order = (int16_t)(m["order"] | 0);
        for (size_t i = 0; i < entityCount; i++) {
            if (!strcmp(entities[i].entityId, id)) {
                entities[i].order = order;
                break;
            }
        }
        applyOrderToLiveCard(id, order);
    }
    saveConfig();
    server.send(200, "text/plain", "ok");
}

// POST /ha-config/remove — Nexus 3d4086d4 item 6's other half: drops one
// entity from the watch list (and its CardStore card) without touching
// host/token/every-other-entity, so the app's "remove" on one of the
// badge's own HA-direct cards doesn't require re-POSTing the whole
// /ha-config body (which the app doesn't have the HA host/token to do
// anyway — those were provisioned outside this app, see HomeAssistantClient.h).
// Body: {"id": "<entity_id>"}.
void handleHaConfigRemovePost() {
    WebServer& server = UsageServer::httpServer();
    if (server.method() != HTTP_POST) {
        server.send(405, "text/plain", "POST only");
        return;
    }
    if (!AuthToken::requireValid(server)) return;

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, server.arg("plain"));
    const char* id = doc["id"] | "";
    if (err || !id[0]) {
        server.send(400, "text/plain", "bad json: need {\"id\":...}");
        return;
    }

    size_t idx = entityCount;
    for (size_t i = 0; i < entityCount; i++) {
        if (!strcmp(entities[i].entityId, id)) { idx = i; break; }
    }
    if (idx == entityCount) {
        server.send(404, "text/plain", "not a watched entity");
        return;
    }
    for (size_t i = idx; i + 1 < entityCount; i++) entities[i] = entities[i + 1];
    entityCount--;
    saveConfig();
    CardStore::remove(id);
    Serial.printf("[ha] removed from watch list via /ha-config/remove id=%s\n", id);

    server.send(200, "text/plain", "ok");
}

const char* cardStateName(CardStore::CardState s) {
    switch (s) {
        case CardStore::CardState::Ok: return "ok";
        case CardStore::CardState::Warn: return "warn";
        case CardStore::CardState::Err: return "err";
        default: return "neutral";
    }
}

// Gilfoyle's pre-flash review of 07bf457: there was no way to verify an
// HA-direct link other than serial (no USB attached to the live unit) or
// Kevin's eyes on the tile. This is that read path — same shared device
// token as /ha-config, read-only, reports what CardStore actually holds
// (not this module's own idea of state) so a stale upsert shows up here
// too.
void handleHaStatusGet() {
    WebServer& server = UsageServer::httpServer();
    if (!AuthToken::requireValid(server)) return;

    JsonDocument doc;
    doc["configured"] = configured();
    doc["connected"] = connected();
    // Nexus 06dd5936 (Carla's QA FAIL on v2.3.4): CardStore is one shared
    // pool across every card source, so "entity never shows up" can mean
    // "store is full of something else" with no other way to tell short of
    // serial access. Surface the numbers that would have caught the
    // scene.office_accent_lights miss immediately.
    doc["cardStore"]["count"] = CardStore::count();
    doc["cardStore"]["max"] = CardStore::MAX_CARDS;
    doc["cardStore"]["free"] = CardStore::MAX_CARDS - CardStore::count();
    JsonArray arr = doc["entities"].to<JsonArray>();
    uint32_t now = millis();
    for (size_t i = 0; i < entityCount; i++) {
        JsonObject o = arr.add<JsonObject>();
        o["id"] = entities[i].entityId;
        o["title"] = entities[i].title;

        const CardStore::Card* card = nullptr;
        for (size_t j = 0; j < CardStore::count(); j++) {
            const CardStore::Card* cand = CardStore::at(j);
            if (cand && strcmp(cand->id, entities[i].entityId) == 0) { card = cand; break; }
        }
        if (card) {
            o["value"] = card->value;
            o["unit"] = card->unit;
            o["state"] = cardStateName(card->state);
            o["receivedAgoMs"] = now - card->receivedAtMs;
        } else {
            o["state"] = "unknown";
        }
    }

    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
}

} // namespace

void begin() {
    loadConfig();
    configRequestQueue = xQueueCreate(1, sizeof(ConfigRequest));
    configResultQueue = xQueueCreate(1, sizeof(bool));
    UsageServer::httpServer().on("/ha-config", HTTP_POST, handleHaConfigPost);
    UsageServer::httpServer().on("/ha-config/reorder", HTTP_POST, handleHaConfigReorderPost);
    UsageServer::httpServer().on("/ha-config/remove", HTTP_POST, handleHaConfigRemovePost);
    UsageServer::httpServer().on("/ha-status", HTTP_GET, handleHaStatusGet);
    wsClient.onEvent(onWsEvent);
}

void loop() {
    if (!configured()) return;
    wsClient.loop();

    uint32_t now = millis();
    if (linkState != LinkState::Connected && now >= nextAttemptMs) {
        // Nexus 453b2f9b round 2: WebSocketsClient::begin() (vendored
        // library) just does `_client.tcp = NULL;` on every call — it does
        // NOT delete whatever WiFiClient `_client.tcp` was still pointing
        // at (either from this same retry loop's own last attempt, or from
        // the library's OWN internal ~500ms reconnect inside wsClient.loop()
        // above, which keeps running the whole time begin() has ever been
        // called once). Every outer retry here orphaned one heap object +
        // one lwIP socket. At this backoff schedule (1s doubling to 30s)
        // that's roughly 7 leaked sockets by ~100s after boot — enough to
        // exhaust the small default socket pool and explain Jared's
        // reproducible "hangs ~100s after boot" finding: once sockets run
        // out, UsageServer's WebServer can't accept new connections and
        // esp_ping can't open a raw socket either, which is exactly the
        // "Wi-Fi still associated, nothing answers HTTP or ICMP" shape of
        // the original incident. wsClient.disconnect() properly stops()+
        // deletes any still-live `_client.tcp` first (WebSocketsClient.cpp's
        // clientIsConnected() cleans up as a side effect even when it isn't
        // "connected" in the WS-protocol sense) — safe to call even when
        // there's nothing to clean up.
        wsClient.disconnect();
        Serial.printf("[ha] connecting to %s:%u ...\n", haHost.c_str(), haPort);
        wsClient.begin(haHost.c_str(), haPort, "/api/websocket");
        linkState = LinkState::Connecting;
        // Always moves forward even if this attempt never fires a single
        // event (e.g. host unreachable, nothing to disconnect from) — the
        // reconnect/backoff state machine must not depend on getting a
        // DISCONNECTED callback to make progress.
        nextAttemptMs = now + backoffMs;
        backoffMs = capMs(backoffMs * 2, BACKOFF_MAX_MS);
    }

    if (linkState == LinkState::Connected) {
        if (!snapshotInProgress && now - lastSnapshotMs >= SNAPSHOT_INTERVAL_MS) {
            startSnapshotAllWatched();
        }
        if (snapshotInProgress) {
            if (snapshotCursor < entityCount) {
                fetchEntityState(entities[snapshotCursor++]);
            } else {
                snapshotInProgress = false;
                lastSnapshotMs = now; // measured from completion, not start
            }
        }
    }
}

// Call this only from ActionWorker's task (see ActionWorker.cpp), same as
// loop() — applies at most one queued /ha-config POST per call so a
// config change is picked up on the next pump tick without ever running
// on the UI/HTTP task that received it.
void pumpConfigRequests() {
    ConfigRequest req;
    if (xQueueReceive(configRequestQueue, &req, 0) == pdTRUE) {
        applyConfigRequest(req);
        bool ok = true;
        xQueueSend(configResultQueue, &ok, 0);
    }
}

bool configured() { return haHost.length() > 0 && haToken.length() > 0; }

bool connected() { return linkState == LinkState::Connected; }

bool isManagedEntity(const char* entityId) { return findEntity(entityId) != nullptr; }

bool handleTap(const char* entityId) {
    if (!configured() || linkState != LinkState::Connected) return false;
    const WatchedEntity* w = findEntity(entityId);
    if (!w) return false;

    const char* svcDomain; const char* svc;
    if (!domainServiceFor(entityId, svcDomain, svc)) return false;
    bool ok = callService(svcDomain, svc, entityId);
    if (ok) fetchEntityState(*w); // reflect the new state right away, don't wait for the state_changed push
    return ok;
}

void setExtraWatch(const char* const* entityIds, size_t count, ExtraStateFn fn) {
    portENTER_CRITICAL(&extraMux);
    extraCount = 0;
    extraFn = fn;
    for (size_t i = 0; i < count && extraCount < MAX_EXTRA; i++) {
        if (!entityIds[i] || !entityIds[i][0]) continue;
        copyStr(extraIds[extraCount++], WatchedEntity::ID_LEN, entityIds[i]);
    }
    portEXIT_CRITICAL(&extraMux);
}

bool restGetState(const char* entityId, JsonDocument& out) {
    if (!configured() || linkState != LinkState::Connected || !entityId || !entityId[0]) return false;
    ResetLog::ActionScope resetLogScope("ha:rr-get-state");
    WiFiClient client;
    HTTPClient http;
    String url = String("http://") + haHost + ":" + haPort + "/api/states/" + entityId;
    if (!http.begin(client, url)) return false;
    http.addHeader("Authorization", "Bearer " + haToken);
    http.setConnectTimeout(2000);
    http.setTimeout(2000);
    int code = http.GET();
    if (code != 200) {
        Serial.printf("[ha] GET /api/states/%s -> HTTP %d\n", entityId, code);
        http.end();
        return false;
    }
    JsonDocument filter;
    buildExtraFilter(filter.as<JsonVariant>());
    DeserializationError err = deserializeJson(out, http.getStream(), DeserializationOption::Filter(filter));
    http.end();
    if (err) {
        Serial.printf("[ha] GET /api/states/%s: bad json (%s)\n", entityId, err.c_str());
        return false;
    }
    return true;
}

bool postService(const char* svcDomain, const char* svc, const char* jsonBody) {
    if (!configured() || linkState != LinkState::Connected) return false;
    ResetLog::ActionScope resetLogScope("ha:rr-call-service");
    WiFiClient client;
    HTTPClient http;
    String url = String("http://") + haHost + ":" + haPort + "/api/services/" + svcDomain + "/" + svc;
    if (!http.begin(client, url)) return false;
    http.addHeader("Authorization", "Bearer " + haToken);
    http.addHeader("Content-Type", "application/json");
    http.setConnectTimeout(2000);
    http.setTimeout(2000);
    int code = http.POST(String(jsonBody ? jsonBody : "{}"));
    http.end();
    bool ok = code >= 200 && code < 300;
    Serial.printf("[ha] %s.%s -> HTTP %d (%s)\n", svcDomain, svc, code, ok ? "ok" : "failed");
    return ok;
}

// Nexus 4c522109 section C: factory reset. Without this, a reset badge
// came back up still holding the previous owner's HA host/token and
// watch-list — begin() reloads "ha_cfg" from NVS at boot regardless of
// what WiFiProvisioning/AuthToken/CardStore just had wiped, so those
// credentials and the cards they drive would have survived the "reset."
// Both callers (CardApp's on-device handler and UsageServer's
// /factory-reset) restart the device immediately after, so clearing the
// in-memory copies here isn't load-bearing — it's done anyway so this
// function leaves the module in a consistent "unconfigured" state on its
// own terms, not just via reboot.
void clearPersisted() {
    Preferences prefs;
    prefs.begin(kNamespace, false);
    prefs.clear();
    prefs.end();

    haHost = "";
    haToken = "";
    entityCount = 0;
}

} // namespace HomeAssistantClient
