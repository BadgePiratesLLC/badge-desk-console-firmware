#pragma once
#include <Arduino.h>

// Host-initiated Wi-Fi change, with rollback — Nexus 4c522109 section A1.
//
// "From the host app, while the device is still online: Devices > Desk >
// Change Wi-Fi... The badge tries the new network and must ROLL BACK to the
// old credentials if it cannot join within about 30s... It reports the
// result, and the host finds the device again over mDNS on the new
// network."
//
// A single radio can't stay on the old network while also testing the new
// one, so this cannot be a synchronous HTTP round trip: POST /wifi
// (UsageServer.cpp) kicks this off and replies immediately (still on the
// OLD network) with "connecting", then this module's tick() — called every
// loop() iteration, same as every other non-blocking worker in this
// codebase — drives the actual connect/rollback/mDNS-restart state machine.
// GET /wifi-status reports state(); a host still on the old network can
// poll it right up until the badge actually switches away (rollback is
// visible there), and a host that ends up on the new network finds the
// badge again via mDNS under its unchanged device name.
//
// Security (Mudge, Nexus 4c522109 pre-build review): the new/old password
// is held in memory only for the duration of one attempt and is never
// logged, never placed in any HTTP response body, and is overwritten the
// moment an attempt resolves (see WiFiChangeManager.cpp's clearPending()).
namespace WiFiChangeManager {

enum class State : uint8_t { Idle, Connecting, Connected, RolledBack };

// True if a change is in-flight or the cooldown below is still active —
// UsageServer.cpp's POST /wifi handler checks this first (Mudge's "rate-
// limit it like /pair": one change attempt at a time, plus a cooldown after
// it resolves, rather than a wrong-guess counter — there is nothing to
// guess here, the token already gates this route).
bool busy();

// Starts an attempt. Returns false (and starts nothing) if busy() is
// already true. Does NOT touch the radio itself: the actual WiFi.begin()
// happens in tick() ~750ms later, so the caller's 202 reply can flush on
// the current link first (Nexus 4c522109 hardware verify — calling
// WiFi.begin() inline lost the reply every time on a real unit). ssid/password are copied internally; the caller's copies
// (e.g. the JSON body buffer) are the caller's to discard/overwrite as it
// sees fit — this module makes its own and clears them when done.
bool begin(const String& ssid, const String& password);

// Call every loop() iteration. Drives the Connecting -> Connected/RolledBack
// transition against CONNECT_TIMEOUT_MS, persists the new credentials
// (WiFiProvisioning::persistCredentials) only on a confirmed Connected, and
// restarts mDNS (Mdns::restart()) once the final network is known either
// way (new on success, old again on rollback).
void tick();

State state();

// The SSID this module last attempted (not the current station SSID,
// which WiFi.SSID() already reports) — UsageServer.cpp's GET /wifi-status
// echoes this for the host's status UI. Never the password, in either
// direction, per Mudge's note.
const String& attemptedSsid();

} // namespace WiFiChangeManager
