#pragma once
#include <stdint.h>
#include <WebServer.h>

// Badge is the display; the host owns the data — this server holds no
// credentials and makes no outbound calls of its own, and requires a
// shared token (AuthToken) on every POST. Two routes live here:
//
//   POST /cards  — the current, feed-agnostic schema (Nexus 7c9c1a15).
//                  A JSON array of generic cards; see CardStore.h and
//                  docs/CardSchema.md. CardApp renders whatever's in
//                  CardStore, regardless of which route put it there.
//   GET  /cards  — Nexus 281ee5a2. Same card shape, read-only, no auth —
//                  lets the badge-served /layout page (and anything else
//                  on the LAN) see the live card set without the device's
//                  write token.
//   GET  /layout — Nexus 281ee5a2 slice 1. The read-only card layout page,
//                  served from the spiffs partition (see uploadfs note in
//                  the .cpp). Edit/drag/add are later slices, not here yet.
//   POST /usage  — DEPRECATED. The original token/spend-shaped payload
//                  from ops/badge_token_pusher.mjs. Kept working for one
//                  release so that pusher doesn't need to move to /cards
//                  in lockstep; internally it's mapped into a single
//                  synthetic card (id "legacy-usage") so it shows up
//                  alongside anything pushed to /cards. TODO: drop this
//                  route once badge_token_pusher.mjs moves to /cards.
//   POST /wifi         — Nexus 4c522109. Token-gated, rate-limited like
//                  /pair (WiFiChangeManager::busy()). {"ssid","password"} —
//                  tries the new network, rolls back to the old one on
//                  failure/timeout. Never echoes the password back.
//   GET  /wifi-status  — token-gated. Poll target for the above.
//   GET/POST /device   — token-gated. Device name (NVS-backed,
//                  DeviceName.h) — also the mDNS hostname's source.
//   POST /factory-reset — token-gated, requires {"confirm":true}. Wipes
//                  Wi-Fi, device name, pairing, and every card; reboots to
//                  first-run.
//
// UsageSnapshot itself stays around only because PetApp (Nexus 2d320f39)
// still reads pctOfLimit/projectedPctOfLimit directly for its state
// machine — that app is explicitly out of scope for the card-schema
// migration, so its data source isn't being touched.
struct UsageSnapshot {
    bool valid = false;          // false until the first successful POST
    uint32_t receivedAtMs = 0;   // millis() at receipt, for staleness checks
    float pctOfLimit = 0;
    float projectedPctOfLimit = 0;
    uint32_t burnRatePerDay = 0;
    uint32_t secondsToReset = 0;
    float spendTodayUsd = -1;        // -1 = not reported by this host
    float claudeEstimateTodayUsd = -1;
};

namespace UsageServer {

// Starts the HTTP listener on the given port (default 80). Call once
// Wi-Fi is connected.
void begin(uint16_t port = 80);

// Must be called every loop() iteration to service pending requests.
void handleClient();

// Closes the listening socket. Nexus 4c522109: WiFiProvisioning's captive
// portal (re-opened from Settings > Wi-Fi > "Set up Wi-Fi again" while the
// badge is already online) binds its own WebServer to the same port 80 —
// the existing listener here must release it first or the portal fails to
// bind and the setup page never comes up. Safe to call even if begin() was
// never reached (e.g. the very first boot, before Wi-Fi connects).
void stop();

// Latest snapshot received. valid=false means no push has landed yet —
// apps must render that as "no data", not as zero.
const UsageSnapshot& latest();

// The one HTTP listener the desk console runs. Other Console servers (e.g.
// AgentStatusServer) register their own POST routes on this instance rather
// than opening a second listener — one badge, one port.
WebServer& httpServer();

} // namespace UsageServer
