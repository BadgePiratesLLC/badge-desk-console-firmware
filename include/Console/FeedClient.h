#pragma once
#include <stdint.h>
#include <stddef.h>
#include "Console/CardStore.h"

// Badge-direct keyless feeds (Nexus 06dd5936 STEP 2 item 2, Jared's 14:59
// ruling, build order position 2 — after HA-direct, before the config page):
// weather (api.weather.gov / NWS), stocks (Yahoo's v8 chart JSON) and sports
// (ESPN's per-team summary) fetched straight from the badge over Wi-Fi, no
// host required. Mirrors badge-console-host's weather.mjs/stocks.mjs/
// sports.mjs plugins closely on purpose — same endpoints, same icon/value
// conventions — so a buyer sees the same tile whether the host happens to be
// running or not.
//
//   - setInsecure() here, and ONLY here — never for HA, OTA, or anything
//     carrying a credential (Jared's ruling; HomeAssistantClient.h's
//     matching note covers the ws:// side of the same boundary). These are
//     public, read-only, unauthenticated feeds, so there is nothing a bad
//     cert could expose.
//   - one TLS session open at a time ("sequential polling", Jared's
//     ruling): loop() below services at most one due feed per call, and the
//     WiFiClientSecure for that fetch is closed before loop() returns, so
//     mbedTLS's ~35-50KB/session RAM cost (the real constraint on a no-
//     PSRAM N16, not flash) is never paid twice at once.
//   - ArduinoJson filtered deserialization streamed straight off the
//     HTTPClient response body (same technique HomeAssistantClient.cpp's
//     fetchEntityState() already uses for HA) keeps peak JSON DOM memory a
//     few KB regardless of wire size.
//   - stocks use Yahoo's v8 JSON, NOT Stooq's CSV endpoint: Stooq's own CSV
//     has been confirmed (badge-console-host, Nexus c5941ef2) to 404 behind
//     a JS proof-of-work challenge from this network, so it is not a usable
//     primary source today — coding the badge against an endpoint already
//     known to be blocked would just move that failure onto hardware. Yahoo
//     is the one actually verified live.
//   - sports queries ESPN's single-team summary endpoint
//     (.../sports/<league>/teams/<team>), not the whole-league scoreboard
//     the ticket's framing worried about — one team's payload is already a
//     fraction of the 50-200KB multi-game scoreboard, so the filter below is
//     defense in depth, not the primary size mitigation.
//
// Interim config entry point: POST /feed-config (same shared-device-token
// convention as HomeAssistantClient's /ha-config) until item 3's real
// config page grows a form for this. GET /feed-status mirrors /ha-status
// for remote verification without serial access.
namespace FeedClient {

void begin();

// Services at most one due feed per call (see "one TLS session" above) —
// call frequently (e.g. every tick of the same background task that pumps
// HomeAssistantClient::loop(), see ActionWorker.cpp) so a due feed doesn't
// sit waiting on a coarse outer interval.
void loop();

// True once at least one feed (weather/stock/sport) is configured — a
// no-op badge (nothing configured yet) can skip this entirely.
bool anyConfigured();

// Wipes the persisted weather/stock/sports config from NVS — Nexus
// 4c522109 section C (factory reset). Without this, a reset badge still
// comes back up polling the previous owner's feeds: begin() reloads this
// module's "feed_cfg" namespace at boot independently of whatever Wi-Fi/
// pairing/cards factory reset wiped.
void clearPersisted();

} // namespace FeedClient
