#include "Console/UsageServer.h"
#include "Console/AppManager.h"
#include "Console/RoomRemoteLink.h"
#include "Console/CardStore.h"
#include "Console/NumberFormat.h"
#include "Console/AuthToken.h"
#include "Console/ActionClient.h"
#include "Console/ConnectionStatus.h"
#include "Console/WiFiChangeManager.h"
#include "Console/WiFiProvisioning.h"
#include "Console/DeviceName.h"
#include "Console/DesktopStore.h"
#include "Console/Mdns.h"
#include "Console/NetWatchdog.h"
#include "Console/HomeAssistantClient.h"
#include "Console/FeedClient.h"
#include "Hardware/BadgeVersion.h"
#include "Hardware/WiFi_Module.h"
#include "Hardware/ResetLog.h"
#include <Arduino.h>
#include <WebServer.h>
#include <ArduinoJson.h>
#include <SPIFFS.h>
#include <WiFi.h>
#include <esp_system.h>
#include <string.h>

namespace UsageServer {

namespace {
WebServer server(80);
UsageSnapshot snapshot;

void copyJsonStr(char* dst, size_t dstLen, JsonVariantConst v, const char* fallback = "") {
    const char* s = v.is<const char*>() ? v.as<const char*>() : fallback;
    strncpy(dst, s ? s : "", dstLen - 1);
    dst[dstLen - 1] = '\0';
}

// Formats a numeric JSON value into a card's fixed-width value buffer.
// Cards may also carry a value that's already a string (host pre-formats
// it, e.g. "12,345,678") — either is accepted, we just stringify whatever
// arrived.
//
// Nexus 7570e7e5: whole numbers are printed EXACTLY (64-bit, commas from
// 1,000 up). This used "%g" on a float, which keeps 6 digits: 12345678
// became "1.23457e+07", and a float can't even hold 9,999,999,999 exactly.
// Fractions (a sensor's 67.45) still go through "%g".
void copyJsonValue(char* dst, size_t dstLen, JsonVariantConst v) {
    if (v.is<const char*>()) {
        copyJsonStr(dst, dstLen, v);
    } else if (v.is<long long>()) {
        NumberFormat::formatNumberValue((double)v.as<long long>(), dst, dstLen);
    } else if (v.is<double>()) {
        NumberFormat::formatNumberValue(v.as<double>(), dst, dstLen);
    } else {
        dst[0] = '\0';
    }
}

// Nexus 453b2f9b: the 2026-11-30 hang left no trace of *why* on anything
// Jared could reach from outside (port 80 dead, ping dead) — this is the
// human-readable half of that postmortem gap, so the next hang (if the
// watchdogs in NetWatchdog.h ever lose a race) at least explains itself on
// the one screen a phone browser can always reach. esp_reset_reason()
// mirrors ESP.getResetReason()'s underlying call but as a short label
// instead of the Arduino core's string, which isn't available on this
// core version.
const char* resetReasonStr() {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON:   return "power-on";
        case ESP_RST_EXT:       return "external pin";
        case ESP_RST_SW:        return "software (ESP.restart/esp_restart)";
        case ESP_RST_PANIC:     return "panic/exception";
        case ESP_RST_INT_WDT:   return "interrupt watchdog";
        case ESP_RST_TASK_WDT:  return "task watchdog (NetWatchdog loop() wedge)";
        case ESP_RST_WDT:       return "other watchdog";
        case ESP_RST_DEEPSLEEP: return "deep sleep wake";
        case ESP_RST_BROWNOUT:  return "brownout";
        case ESP_RST_SDIO:      return "SDIO";
        default:                return "unknown";
    }
}

bool parseCard(JsonObjectConst o, CardStore::Card& out) {
    const char* id = o["id"] | "";
    if (id[0] == '\0') return false; // id is the stable key — a card without one can't be upserted

    CardStore::Card c;
    copyJsonStr(c.id, CardStore::Card::ID_LEN, o["id"]);
    copyJsonStr(c.title, CardStore::Card::TITLE_LEN, o["title"]);
    copyJsonValue(c.value, CardStore::Card::VALUE_LEN, o["value"]);
    copyJsonStr(c.unit, CardStore::Card::UNIT_LEN, o["unit"]);
    copyJsonStr(c.subtitle, CardStore::Card::SUBTITLE_LEN, o["subtitle"]);
    copyJsonStr(c.editLabel, CardStore::Card::EDIT_LABEL_LEN, o["editLabel"]);
    copyJsonStr(c.editValue, CardStore::Card::EDIT_VALUE_LEN, o["editValue"]);
    c.state = CardStore::cardStateFromString(o["state"] | "neutral");
    c.type = CardStore::cardTypeFromString(o["type"] | "info");
    c.icon = CardStore::cardIconFromString(o["icon"] | "none");
    c.color = CardStore::parseHexColor(o["color"] | "");

    uint8_t t = 0;
    JsonArrayConst trend = o["trend"].as<JsonArrayConst>();
    for (JsonVariantConst v : trend) {
        if (t >= CardStore::Card::MAX_TREND) break;
        c.trend[t++] = v.as<float>();
    }
    c.trendCount = t;

    c.updatedAt = o["updatedAt"] | 0;
    c.ttlSeconds = o["ttlSeconds"] | 0;
    c.order = o["order"] | 0;
    c.receivedAtMs = millis();

    out = c;
    return true;
}

void handleCardsPost() {
    NetWatchdog::noteRequestServed();
    if (server.method() != HTTP_POST) {
        server.send(405, "text/plain", "POST only");
        return;
    }
    if (!AuthToken::requireValid(server)) return;

    // Remember this host as where button-card taps get reported back to
    // (Nexus 7c9c1a15 HA-plugin addition). A host that doesn't send
    // X-Action-Port just doesn't get button taps — nothing else changes.
    ActionClient::recordHost(server.client().remoteIP(), (uint16_t)server.header("X-Action-Port").toInt());

    JsonDocument doc; // ArduinoJson v7 — sizes itself
    DeserializationError err = deserializeJson(doc, server.arg("plain"));
    if (err || !doc.is<JsonArray>()) {
        server.send(400, "text/plain", "bad json: expected an array of cards");
        return;
    }

    // The host reached us, authenticated, and spoke valid card JSON — that's
    // what the header's connection indicator means by "connected", regardless
    // of how many individual cards get accepted/rejected below.
    ConnectionStatus::recordPush(server.client().remoteIP());

    uint16_t accepted = 0, rejected = 0;
    for (JsonObjectConst o : doc.as<JsonArrayConst>()) {
        // Nexus 281ee5a2 slice 2: a card entry with "remove": true deletes
        // that id instead of upserting it — the one wire-format addition
        // the layout editor's Delete tile needed. Every other field on
        // such an entry is ignored; only `id` matters.
        if (o["remove"] | false) {
            const char* id = o["id"] | "";
            if (id[0] != '\0' && CardStore::remove(id)) {
                accepted++;
            } else {
                rejected++;
            }
            continue;
        }
        CardStore::Card c;
        if (parseCard(o, c) && CardStore::upsert(c)) {
            accepted++;
        } else {
            rejected++;
        }
    }

    char msg[48];
    snprintf(msg, sizeof(msg), "ok: %u accepted, %u rejected", accepted, rejected);
    server.send(200, "text/plain", msg);
}

// GET /cards — Nexus 281ee5a2 slice 1 (read-only layout view). Mirrors the
// POST /cards wire shape (CardSchema.md) so the on-badge layout page and
// any future host-side viewer can reuse the same parser. Unauthenticated
// on purpose: it's a read-only snapshot of what's already visibly on the
// console's screen, not a credential or a write path — requiring the
// device's pairing token here would defeat the point of "walk up on the
// LAN and look at the layout."
void handleCardsGet() {
    NetWatchdog::noteRequestServed();
    JsonDocument doc;
    JsonArray arr = doc.to<JsonArray>();
    size_t n = CardStore::count();
    for (size_t i = 0; i < n; i++) {
        const CardStore::Card* c = CardStore::at(i);
        if (!c) continue;
        JsonObject o = arr.add<JsonObject>();
        o["id"] = c->id;
        o["title"] = c->title;
        o["value"] = c->value;
        o["unit"] = c->unit;
        o["subtitle"] = c->subtitle;
        if (c->editLabel[0] != '\0') {
            o["editLabel"] = c->editLabel;
            o["editValue"] = c->editValue;
        }
        o["state"] = CardStore::cardStateToString(c->state);
        o["type"] = CardStore::cardTypeToString(c->type);
        o["icon"] = CardStore::cardIconToString(c->icon);
        if (c->color != CardStore::COLOR_UNSET) {
            char hex[8];
            snprintf(hex, sizeof(hex), "#%06X", (unsigned)(c->color & 0xFFFFFFu));
            o["color"] = hex;
        }
        o["order"] = c->order;
    }
    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
}

// GET /layout — Nexus 281ee5a2 slice 1: the badge-served, read-only card
// layout page (06dd5936 item 3's "on-badge page" groundwork).
//
// Gilfoyle's hardware verify (Nexus 281ee5a2, 2026-12-05) found this
// previously served from the spiffs partition, written only by
// `pio run -e desk_console -t uploadfs` over USB. OTA writes app0/app1
// and never touches spiffs, so every console that only ever got OTA
// updates — every buyer's unit — got a permanent 501 here. Fixed by
// linking assets/layout_html.gz (built from data/layout.html via
// `gzip -9 -c data/layout.html > assets/layout_html.gz`, kept in sync by
// hand since this page doesn't change often) straight into the app
// image via platformio.ini's board_build.embed_files, so it ships with
// every normal OTA push. data/layout.html + the spiffs upload path stay
// as an optional USB override for dev boards; they are no longer load
// -bearing for buyers.
extern "C" const uint8_t _binary_assets_layout_html_gz_start[];
extern "C" const uint8_t _binary_assets_layout_html_gz_end[];

void handleLayoutGet() {
    NetWatchdog::noteRequestServed();
    const size_t embeddedLen = _binary_assets_layout_html_gz_end - _binary_assets_layout_html_gz_start;
    if (embeddedLen > 0) {
        server.sendHeader("Content-Encoding", "gzip");
        server.send_P(200, "text/html", (PGM_P)_binary_assets_layout_html_gz_start, embeddedLen);
        return;
    }
    // Dev-board fallback: USB-uploaded spiffs copy, if present.
    if (SPIFFS.exists("/layout.html")) {
        File f = SPIFFS.open("/layout.html", "r");
        server.streamFile(f, "text/html");
        f.close();
        return;
    }
    server.send(501, "text/plain",
        "layout page missing from both the embedded image and spiffs — "
        "rebuild with assets/layout_html.gz present");
}

// POST /tile-edit — Nexus 281ee5a2 slice 2 (layout editor, edit-in-place).
// Received from the browser viewing the badge's own /layout page (same
// origin, so no X-Auth-Token to type — same reasoning as GET /cards and
// GET /layout being unauthenticated: this is the badge's own LAN-local
// convenience page, not a credential surface). Body:
// {"id": "<card id>", "value"?: "<new editValue>", "color"?: "#RRGGBB",
// "delete"?: true}. This handler does no editing itself — it's a dumb
// relay to whichever host last pushed /cards, over the same reverse
// channel button-card taps already use (ActionClient), carrying the
// badge's real AuthToken on that hop. The host decides what the edit
// means (symbol/team/city/entity swap, color override, disable) and
// re-pushes updated cards; the /layout page's own 2s poll picks that up.
void handleTileEditPost() {
    NetWatchdog::noteRequestServed();
    if (server.method() != HTTP_POST) {
        server.send(405, "text/plain", "POST only");
        return;
    }
    String body = server.arg("plain");
    JsonDocument doc;
    if (deserializeJson(doc, body) || !(doc["id"] | "")[0]) {
        server.send(400, "text/plain", "bad json: need at least {\"id\":...}");
        return;
    }
    if (!ActionClient::hasHost()) {
        server.send(502, "text/plain", "no host has pushed cards to this badge yet this boot");
        return;
    }
    int hostStatus = 0;
    bool ok = ActionClient::sendEdit(body.c_str(), &hostStatus);
    if (ok) {
        server.send(200, "text/plain", "ok");
    } else {
        char msg[80];
        snprintf(msg, sizeof(msg), "host rejected edit (status %d)", hostStatus);
        server.send(hostStatus >= 400 && hostStatus < 600 ? hostStatus : 502, "text/plain", msg);
    }
}

// POST /tile-move — Nexus 281ee5a2 slice 3 (layout editor, drag/reorder).
// Body: {"moves": [{"id": "<card id>", "order": <int>}, ...]}. Same dumb-
// relay shape as /tile-edit above (unauthenticated, same-origin
// convenience page), carrying the whole affected-card set in one call
// instead of one HTTP round trip per moved tile: the browser already
// knows every card's new 0-based display position once a drag settles,
// so it sends all of them and lets the host update its own order
// bookkeeping atomically rather than risk the badge seeing a half-applied
// reorder across several single-card edits. The badge does not reorder
// its own CardStore here — same as /tile-edit, this is a relay to
// whichever host last pushed cards; the host decides how it stores order
// and re-pushes the result, which the layout page's own 2s /cards poll
// picks up.
void handleTileMovePost() {
    NetWatchdog::noteRequestServed();
    if (server.method() != HTTP_POST) {
        server.send(405, "text/plain", "POST only");
        return;
    }
    String body = server.arg("plain");
    JsonDocument doc;
    if (deserializeJson(doc, body) || !doc["moves"].is<JsonArray>() || doc["moves"].as<JsonArray>().size() == 0) {
        server.send(400, "text/plain", "bad json: need {\"moves\":[{\"id\",\"order\"}, ...]}");
        return;
    }
    for (JsonVariant m : doc["moves"].as<JsonArray>()) {
        if (!(m["id"] | "")[0]) {
            server.send(400, "text/plain", "bad json: every move needs a non-empty id");
            return;
        }
    }
    if (!ActionClient::hasHost()) {
        server.send(502, "text/plain", "no host has pushed cards to this badge yet this boot");
        return;
    }
    int hostStatus = 0;
    bool ok = ActionClient::sendMove(body.c_str(), &hostStatus);
    if (ok) {
        server.send(200, "text/plain", "ok");
    } else {
        char msg[80];
        snprintf(msg, sizeof(msg), "host rejected move (status %d)", hostStatus);
        server.send(hostStatus >= 400 && hostStatus < 600 ? hostStatus : 502, "text/plain", msg);
    }
}

// POST /tile-add — Nexus 281ee5a2 slice 4 (layout editor, "+ Add"). Body:
// {"pluginId": "<feed id>", "value": "<buyer input>"} — a tap on an empty
// slot's "+ Add" button, where the browser already picked which feed
// type (pluginId) and collected the one text value that feed needs (a
// symbol, a city, etc.). Same dumb-relay shape as /tile-edit/-move above
// (unauthenticated, same-origin convenience page): this handler does no
// validation of the value itself, it just forwards to whichever host
// last pushed cards and reports back whatever that host decided
// (success, "already at max", "unrecognized city", ...) so the browser
// can show the buyer exactly why an add failed.
void handleTileAddPost() {
    NetWatchdog::noteRequestServed();
    if (server.method() != HTTP_POST) {
        server.send(405, "text/plain", "POST only");
        return;
    }
    String body = server.arg("plain");
    JsonDocument doc;
    if (deserializeJson(doc, body) || !(doc["pluginId"] | "")[0] || !(doc["value"] | "")[0]) {
        server.send(400, "text/plain", "bad json: need {\"pluginId\":..., \"value\":...}");
        return;
    }
    if (!ActionClient::hasHost()) {
        server.send(502, "text/plain", "no host has pushed cards to this badge yet this boot");
        return;
    }
    int hostStatus = 0;
    bool ok = ActionClient::sendAdd(body.c_str(), &hostStatus);
    if (ok) {
        server.send(200, "text/plain", "ok");
    } else {
        char msg[80];
        snprintf(msg, sizeof(msg), "host rejected add (status %d)", hostStatus);
        server.send(hostStatus >= 400 && hostStatus < 600 ? hostStatus : 502, "text/plain", msg);
    }
}

// DEPRECATED path — see UsageServer.h. Every field here is optional-safe:
// a host that hasn't computed a metric yet (e.g. spendTodayUsd) sends it
// as null/absent rather than a fabricated 0, and we preserve that as
// "not reported" in UsageSnapshot for PetApp. Separately, the same POST
// is folded into one synthetic card so CardApp shows it too.
void handleUsagePost() {
    NetWatchdog::noteRequestServed();
    if (server.method() != HTTP_POST) {
        server.send(405, "text/plain", "POST only");
        return;
    }
    if (!AuthToken::requireValid(server)) return;

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, server.arg("plain"));
    if (err) {
        server.send(400, "text/plain", "bad json");
        return;
    }

    snapshot.pctOfLimit = doc["pctOfLimit"] | 0.0f;
    snapshot.projectedPctOfLimit = doc["projectedPctOfLimit"] | 0.0f;
    snapshot.burnRatePerDay = doc["burnRatePerDay"] | 0;
    snapshot.secondsToReset = doc["secondsToReset"] | 0;
    snapshot.spendTodayUsd = doc["spendTodayUsd"].is<float>() ? doc["spendTodayUsd"].as<float>() : -1.0f;
    snapshot.claudeEstimateTodayUsd = doc["claudeEstimateTodayUsd"].is<float>() ? doc["claudeEstimateTodayUsd"].as<float>() : -1.0f;
    snapshot.receivedAtMs = millis();
    snapshot.valid = true;

    CardStore::Card c;
    strncpy(c.id, "legacy-usage", CardStore::Card::ID_LEN - 1);
    c.id[CardStore::Card::ID_LEN - 1] = '\0';
    strncpy(c.title, "Token Usage", CardStore::Card::TITLE_LEN - 1);
    c.title[CardStore::Card::TITLE_LEN - 1] = '\0';
    snprintf(c.value, CardStore::Card::VALUE_LEN, "%.0f", snapshot.pctOfLimit);
    strncpy(c.unit, "%", CardStore::Card::UNIT_LEN - 1);
    c.unit[CardStore::Card::UNIT_LEN - 1] = '\0';
    snprintf(c.subtitle, CardStore::Card::SUBTITLE_LEN, "%lu/day burn",
             (unsigned long)snapshot.burnRatePerDay);
    c.state = snapshot.pctOfLimit >= 85 ? CardStore::CardState::Err
            : (snapshot.pctOfLimit >= 60 ? CardStore::CardState::Warn : CardStore::CardState::Ok);
    c.trendCount = 0;
    c.updatedAt = 0; // host didn't send one on this deprecated path — see UsageSnapshot.receivedAtMs instead
    c.ttlSeconds = 5 * 60; // matches the old STALE_AFTER_MS aging TokenMeterApp used
    c.order = -1; // legacy card floats to the front until real cards arrive
    c.receivedAtMs = snapshot.receivedAtMs;
    CardStore::upsert(c);

    server.send(200, "text/plain", "ok (deprecated route — see /cards)");
}

// GET / — Nexus 2f45b023, Jared: a person who browses to the address shown
// on the Cards screen used to get a bare 404 (checked /, /cards, /status,
// /api). This is a dumb renderer with no credentials of its own, so there
// is no real "landing page" to build — just enough plain text that a
// confused visitor understands what they are looking at and what to do
// next, instead of a 404.
void handleRootGet() {
    NetWatchdog::noteRequestServed();

    // Free/min-free heap on the line below — Nexus 06dd5936 STEP 2 needs a
    // real on-hardware baseline (no PSRAM worst case) before sizing the
    // on-badge TLS feed work or the HA WebSocket client; this is the
    // cheapest way to read it (curl, no serial cable) once this build is
    // actually running on a board. ESP.getMinFreeHeap() is the low-water
    // mark since boot, which is the number that actually matters for
    // sizing — getFreeHeap() alone hides a transient dip that already
    // happened and recovered.
    //
    // Uptime + reset reason added for Nexus 453b2f9b: the 2026-11-30 hang
    // had no uptime/reason readback anywhere outside serial, so there was
    // no way to tell "just booted" from "been wedged for an hour" short of
    // a USB cable on a desk badge nobody was going to unplug and bring to
    // a bench. Both are cheap enough to read fresh on every GET.
    uint32_t upSeconds = millis() / 1000;
    char body[768];
    snprintf(body, sizeof(body),
        "BadgePirates desk console (badge-console-host display), v%s.\n"
        "Uptime: %lus. Last reset: %s.\n"
        "Heap: %u free / %u min-free bytes (no PSRAM on this die if both numbers are small and equal).\n"
        "\n"
        "This page is not the app. To send data to this badge:\n"
        "1. Install badge-console-host on a computer on this Wi-Fi.\n"
        "   https://github.com/BadgePiratesLLC/badge-console-host\n"
        "2. On the badge, open the Cards screen and press Pair.\n"
        "3. Type the 6-digit code shown into badge-console-host.\n",
        BADGE_VERSION, (unsigned long)upSeconds, resetReasonStr(),
        (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap());
    String out(body);

    // Nexus 453b2f9b round 2: resetReasonStr() above only ever answers for
    // THIS boot — the moment this badge restarts itself again, that's
    // gone. This is the across-reboots half: up to the last 5 restarts
    // this badge has ever triggered on its own, each with the heap levels
    // right before it restarted (not after), so a hang that keeps
    // recurring is diagnosable from a phone browser without catching it
    // live.
    String history = ResetLog::historyText();
    out += "\nRecent self-triggered restarts (newest first):\n";
    out += history.length() ? history : "  (none recorded)\n";

    server.send(200, "text/plain", out);
}

// POST /pair {"code": "123456"} — Nexus 2f45b023. The one exchange step
// that lets badge-console-host turn a human-typeable, short-lived code
// into the long-lived device token it needs for /cards and /usage, without
// a human ever reading or copying that token. No AuthToken::requireValid()
// here on purpose: proving you can read the code off the badge's own
// screen (plus the lockout below) IS the auth for this one route.
void handlePairPost() {
    NetWatchdog::noteRequestServed();
    if (server.method() != HTTP_POST) {
        server.send(405, "text/plain", "POST only");
        return;
    }

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, server.arg("plain"));
    String code = (!err && doc["code"].is<const char*>()) ? String(doc["code"].as<const char*>()) : "";

    String deviceToken;
    AuthToken::PairResult result = AuthToken::exchangePairCode(code, deviceToken);
    switch (result) {
        case AuthToken::PairResult::Ok: {
            JsonDocument resp;
            resp["token"] = deviceToken;
            String out;
            serializeJson(resp, out);
            server.send(200, "application/json", out);
            break;
        }
        case AuthToken::PairResult::BadCode:
            server.send(401, "text/plain", "wrong code");
            break;
        case AuthToken::PairResult::Expired:
            server.send(410, "text/plain", "no active pairing code — generate a new one on the badge");
            break;
        case AuthToken::PairResult::LockedOut:
            server.send(429, "text/plain", "too many wrong codes — locked out for a few minutes");
            break;
    }
}

// POST /wifi {"ssid": "...", "password": "..."} — Nexus 4c522109 section A1.
// Token-gated (never unauthenticated, per Mudge's pre-build review) and
// rate-limited the same way /pair is: WiFiChangeManager::busy() refuses a
// second attempt while one is in flight or still in its post-resolution
// cooldown, same shape as AuthToken's pairing lockout. Replies immediately
// — while still on the OLD network — with "connecting"; the actual
// connect/rollback happens in WiFiChangeManager::tick() off the main loop,
// see that module's header for why this can't be a synchronous round trip.
// The submitted password is never echoed back here or anywhere else, and
// never reaches Serial — only WiFi.begin() ever sees it.
void handleWifiPost() {
    if (server.method() != HTTP_POST) {
        server.send(405, "text/plain", "POST only");
        return;
    }
    if (!AuthToken::requireValid(server)) return;

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, server.arg("plain"));
    const char* ssid = (!err && doc["ssid"].is<const char*>()) ? doc["ssid"].as<const char*>() : "";
    const char* password = (!err && doc["password"].is<const char*>()) ? doc["password"].as<const char*>() : "";
    if (!ssid || ssid[0] == '\0') {
        server.send(400, "text/plain", "ssid required");
        return;
    }

    if (WiFiChangeManager::busy()) {
        server.send(429, "text/plain", "a Wi-Fi change is already in progress or just finished — try again shortly");
        return;
    }

    if (!WiFiChangeManager::begin(String(ssid), String(password))) {
        server.send(409, "text/plain", "no known-good network on file to roll back to — refusing to switch");
        return;
    }
    server.send(202, "application/json", "{\"status\":\"connecting\"}");
}

// GET /wifi-status — token-gated, polled by the host while it waits out
// WiFiChangeManager's connect/rollback window. Never includes a password,
// old or new, in either direction (Mudge's note) — only the SSID being
// attempted, which isn't a secret.
void handleWifiStatusGet() {
    if (!AuthToken::requireValid(server)) return;

    const char* stateStr = "idle";
    switch (WiFiChangeManager::state()) {
        case WiFiChangeManager::State::Connecting:  stateStr = "connecting";  break;
        case WiFiChangeManager::State::Connected:   stateStr = "connected";   break;
        case WiFiChangeManager::State::RolledBack:  stateStr = "rolled_back"; break;
        default: break;
    }

    JsonDocument resp;
    resp["state"] = stateStr;
    resp["attemptedSsid"] = WiFiChangeManager::attemptedSsid();
    resp["currentSsid"] = WiFi.SSID();
    String out;
    serializeJson(resp, out);
    server.send(200, "application/json", out);
}

// GET /device — token-gated. Device identity for the host's Devices list
// (Nexus 4c522109 section B / fc835411's per-device rows).
void handleDeviceGet() {
    if (!AuthToken::requireValid(server)) return;

    JsonDocument resp;
    resp["name"] = DeviceName::get();
    resp["firmwareVersion"] = BADGE_VERSION;
    resp["ip"] = getWiFiIPAddress();
    DesktopStore::addToDeviceJson(resp); // Nexus 799184b1
    String out;
    serializeJson(resp, out);
    server.send(200, "application/json", out);
}

// POST /device {"name": "..."} — Nexus 4c522109 section B: "Settable from
// the host (Devices > rename)." Token-gated. Restarts mDNS under the new
// hostname immediately so a host watching for the badge doesn't have to
// wait for a reboot to see the new .local name.
void handleDevicePost() {
    if (server.method() != HTTP_POST) {
        server.send(405, "text/plain", "POST only");
        return;
    }
    if (!AuthToken::requireValid(server)) return;

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, server.arg("plain"));
    const char* name = (!err && doc["name"].is<const char*>()) ? doc["name"].as<const char*>() : "";
    if (!DeviceName::setAndPersist(String(name))) {
        server.send(400, "text/plain", "bad name: must be 1-32 characters");
        return;
    }
    Mdns::restart();
    server.send(200, "application/json", "{\"ok\":true}");
}

// POST /factory-reset {"confirm": true} — Nexus 4c522109 section C. Clears
// Wi-Fi credentials, the device name, the pairing token, and every card,
// then reboots straight into first-run setup — same state as a unit fresh
// from the factory. Token-gated like every other write route here (an
// unauthenticated caller cannot brick a paired badge this way); `confirm`
// is a lightweight guard against an accidental/malformed call triggering an
// irreversible action, on top of whatever confirm step the caller's own UI
// already ran.
void handleFactoryResetPost() {
    if (server.method() != HTTP_POST) {
        server.send(405, "text/plain", "POST only");
        return;
    }
    if (!AuthToken::requireValid(server)) return;

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, server.arg("plain"));
    bool confirm = !err && (doc["confirm"] | false);
    if (!confirm) {
        server.send(400, "text/plain", "missing {\"confirm\":true} — this action is irreversible");
        return;
    }

    server.send(200, "text/plain", "ok — resetting");
    delay(200); // let the response flush before the restart below

    CardStore::clear();
    WiFiProvisioning::clearPersisted();
    DeviceName::clearPersisted();
    HomeAssistantClient::clearPersisted();
    FeedClient::clearPersisted();
    RoomRemoteLink::clearPersisted();                           // Nexus 3844dcbc
    AppManager::setHomeScreen(RoomRemoteCore::HomeScreen::Classic);
    AuthToken::factoryReset();

    delay(300);
    ESP.restart();
}
} // namespace

void begin(uint16_t port) {
    // So AuthToken::requireValid() can read X-Auth-Token and
    // handleCardsPost() can read X-Action-Port — WebServer doesn't
    // capture any headers by default.
    static const char* kHeaderKeys[] = { "X-Auth-Token", "X-Action-Port" };
    server.collectHeaders(kHeaderKeys, 2);
    server.on("/", HTTP_GET, handleRootGet);
    server.on("/cards", HTTP_POST, handleCardsPost);
    server.on("/cards", HTTP_GET, handleCardsGet);
    server.on("/layout", HTTP_GET, handleLayoutGet);
    server.on("/tile-edit", HTTP_POST, handleTileEditPost);
    server.on("/tile-move", HTTP_POST, handleTileMovePost);
    server.on("/tile-add", HTTP_POST, handleTileAddPost);
    server.on("/usage", HTTP_POST, handleUsagePost);
    server.on("/pair", HTTP_POST, handlePairPost);
    server.on("/wifi", HTTP_POST, handleWifiPost);
    server.on("/wifi-status", HTTP_GET, handleWifiStatusGet);
    DesktopStore::begin();
    DesktopStore::registerRoutes(server);
    server.on("/device", HTTP_GET, handleDeviceGet);
    server.on("/device", HTTP_POST, handleDevicePost);
    server.on("/factory-reset", HTTP_POST, handleFactoryResetPost);

    // true = format the spiffs partition if mounting fails — expected on
    // the very first boot that reaches this code, since the partition
    // table has always reserved this spiffs slot (default_16MB.csv) but
    // nothing ever mounted it before this ticket. A board that's already
    // been uploadfs'd just mounts normally.
    if (!SPIFFS.begin(true)) {
        Serial.println("[layout] SPIFFS mount/format failed — GET /layout will 501 until retried");
    }
    server.begin(port);
}

void handleClient() {
    server.handleClient();
}

void stop() {
    server.stop();
}

const UsageSnapshot& latest() {
    return snapshot;
}

WebServer& httpServer() {
    return server;
}

} // namespace UsageServer
