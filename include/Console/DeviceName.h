#pragma once
#include <Arduino.h>

// Per-device display name — Nexus 4c522109 (desk console post-setup: device
// naming). Lets a buyer with more than one console tell them apart ("Desk",
// "Bedside") instead of every unit showing the same generic product name.
//
// Persisted in its own NVS namespace (same Preferences mechanism
// WiFiProvisioning/AuthToken already use), settable from either side:
//   - on the badge, Settings > Device > Rename (CardApp.cpp)
//   - from the host, POST /device {"name": "..."} (UsageServer.cpp)
// and read by both the Settings screen and GET /device. Also backs the
// sanitised mDNS hostname (Mdns.h) and the connection-indicator detail view
// (Nexus 7175f3fc).
namespace DeviceName {

// Loads the persisted name, if any. Call once during setup(), before
// anything reads get() (the Wi-Fi/mDNS bring-up, the HTTP server, CardApp).
void begin();

// The current device name. Never empty: falls back to "Desk Console " plus
// the last 4 hex digits of the station MAC on a unit that's never been
// renamed, exactly as the ticket spec calls for, computed once in begin()
// and cached — no flash read on the hot path.
const String& get();

// Validates and persists a new name (trims whitespace, rejects empty,
// caps length — see MAX_LEN). Returns false and leaves the stored name
// unchanged on a rejected input. Read-back verified against a transient NVS
// write failure, same pattern as AuthToken::commitState().
bool setAndPersist(const String& name);

static constexpr uint8_t MAX_LEN = 32;

// Lowercases, replaces anything that isn't [a-z0-9-] with '-', collapses
// repeats, and strips the current name's own "desk console" prefix (if
// present) before an mDNS hostname label is built from it — see Mdns.h,
// which is the only intended caller. Exposed here (not in Mdns.h) because
// it operates purely on a name string, nothing mDNS-specific.
String sanitizeForHostnameLabel(const String& name);

// Clears the persisted name — Nexus 4c522109 section C (factory reset).
// The next get() call recomputes the MAC-suffix default.
void clearPersisted();

} // namespace DeviceName
